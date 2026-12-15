#pragma once
#include "runtime.hpp"
#include "device.hpp"
#include "gpu_texture.hpp"

#include <glm/glm.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace mngl::two_d
{
	class mesh;
	class font;
	class renderer;
	class svg_object;
} // namespace mngl::two_d

namespace mngl
{
	class texture;
}

namespace mngl::gpu
{
	class batcher2d;
	class buffer;
	class render_pass;
	class compute_pass;
	namespace detail
	{
		class gpu_copy_pass;
	}

	class command_buffer
	{
	public:
		// Adopts a raw command buffer without a device lease; the caller keeps the device alive.
		// It must be wrapped on the thread that acquired it.
		explicit command_buffer(SDL_GPUCommandBuffer* cb) noexcept
		    : owner_thread(std::this_thread::get_id()), handle(cb)
		{
		}

		command_buffer(const device& dev, SDL_GPUCommandBuffer* cb) noexcept
		    : owner_thread(std::this_thread::get_id()), m_device_owner(dev), handle(cb), dev(dev.raw())
		{
		}

		command_buffer(const device& dev)
		    : owner_thread(std::this_thread::get_id()), m_device_owner(dev), dev(dev.raw())
		{
			::mngl::check_sdl(handle = SDL_AcquireGPUCommandBuffer(dev.raw()));
		}

		// Unsubmitted work is canceled on destruction when no pass remains active. If a swapchain texture was
		// acquired, the buffer is submitted because SDL forbids canceling it. Call submit() to execute
		// recorded work.
		~command_buffer() noexcept { finish_noexcept(); }

		// Запрещаем копирование
		command_buffer(const command_buffer&) = delete;
		command_buffer& operator=(const command_buffer&) = delete;

		// Command buffer may only be moved on the thread that acquired it. Moves preserve active-pass tracking;
		// move-assignment refuses to replace a destination that still has an active pass.
		command_buffer(command_buffer&& o)
		    : owner_thread(require_owner_thread(o)), m_device_owner(std::move(o.m_device_owner)),
		      m_active_pass_state(std::move(o.m_active_pass_state)), handle(std::exchange(o.handle, nullptr)),
		      dev(std::exchange(o.dev, nullptr)),
		      m_swapchain_texture_acquired(std::exchange(o.m_swapchain_texture_acquired, false)),
		      m_retained_resources(std::move(o.m_retained_resources)),
		      m_completion_callbacks(std::move(o.m_completion_callbacks))
		{
			o.m_device_owner.reset();
		}

		command_buffer& operator=(command_buffer&& o)
		{
			if (this != &o)
			{
				ensure_owner_thread();
				o.ensure_owner_thread();
				ensure_no_active_pass();
				o.ensure_no_active_pass();
				finish_noexcept();
				m_device_owner = std::move(o.m_device_owner);
				o.m_device_owner.reset();
				m_active_pass_state = std::move(o.m_active_pass_state);
				handle = std::exchange(o.handle, nullptr);
				dev = std::exchange(o.dev, nullptr);
				m_swapchain_texture_acquired = std::exchange(o.m_swapchain_texture_acquired, false);
				m_retained_resources = std::move(o.m_retained_resources);
				m_completion_callbacks = std::move(o.m_completion_callbacks);
			}
			return *this;
		}

		SDL_GPUCommandBuffer* raw()
		{
			ensure_owner_thread();
			return handle;
		}

		const SDL_GPUCommandBuffer* raw() const
		{
			ensure_owner_thread();
			return handle;
		}

		SDL_GPUDevice* device_raw() const
		{
			ensure_owner_thread();
			return dev;
		}

		bool valid() const
		{
			ensure_owner_thread();
			return handle != nullptr;
		}

		// Explicitly submit recorded work to the GPU queue.
		void submit()
		{
			ensure_owner_thread();
			ensure_no_active_pass();
			if (handle)
			{
				auto* pending = std::exchange(handle, nullptr);
				dev = nullptr;
				const bool submitted = SDL_SubmitGPUCommandBuffer(pending);
				m_swapchain_texture_acquired = false;
				complete(submitted);
				::mngl::check_sdl(submitted);
				m_retained_resources.clear();
				m_device_owner.reset();
			}
		}

		void cancel()
		{
			ensure_owner_thread();
			ensure_no_active_pass();
			if (m_swapchain_texture_acquired) [[unlikely]]
			{
				throw std::logic_error("Cannot cancel a GPU command buffer after acquiring a swapchain "
				                       "texture; submit it instead");
			}
			if (handle)
			{
				auto* pending = std::exchange(handle, nullptr);
				dev = nullptr;
				const bool canceled = SDL_CancelGPUCommandBuffer(pending);
				m_swapchain_texture_acquired = false;
				complete(false);
				::mngl::check_sdl(canceled);
				m_retained_resources.clear();
				m_device_owner.reset();
			}
		}

		texture acquire_swapchain_texture(window& win)
		{
			ensure_owner_thread();
			if (!SDL_IsMainThread()) [[unlikely]]
			{
				throw std::logic_error(
				    "Swapchain textures must be acquired on the thread that created the window");
			}
			if (!handle) [[unlikely]]
			{
				throw std::logic_error("Cannot acquire a swapchain texture without a valid command buffer");
			}
			if (!dev) [[unlikely]]
			{
				throw std::logic_error("Cannot acquire a swapchain texture without its GPU device");
			}
			if (!m_device_owner) [[unlikely]]
			{
				throw std::logic_error(
				    "Cannot create an owned swapchain texture from a borrowed command buffer");
			}

			SDL_GPUTexture* tex_handle = nullptr;
			glm::uvec2 size = {0, 0};
			::mngl::check_sdl(
			    SDL_WaitAndAcquireGPUSwapchainTexture(handle, win.raw(), &tex_handle, &size.x, &size.y));
			m_swapchain_texture_acquired = m_swapchain_texture_acquired || tex_handle != nullptr;
			auto fmt = static_cast<texture_format>(SDL_GetGPUSwapchainTextureFormat(dev, win.raw()));
			return texture(*m_device_owner, tex_handle, fmt, size);
		}

	private:
		// Shared state keeps the active-pass marker attached when the command buffer moves.
		struct pass_state
		{
			bool active = true;
		};

		class pass_lease
		{
		public:
			pass_lease() noexcept = default;
			pass_lease(const pass_lease&) = delete;
			pass_lease& operator=(const pass_lease&) = delete;

			pass_lease(pass_lease&& other) noexcept : state(std::move(other.state)) {}

			pass_lease& operator=(pass_lease&& other) noexcept
			{
				if (this != &other)
				{
					reset();
					state = std::move(other.state);
				}
				return *this;
			}

			~pass_lease() noexcept { reset(); }

			void reset() noexcept
			{
				if (state)
				{
					state->active = false;
					state.reset();
				}
			}

		private:
			friend class command_buffer;
			explicit pass_lease(std::shared_ptr<pass_state> state) noexcept : state(std::move(state)) {}

			std::shared_ptr<pass_state> state;
		};

		friend class batcher2d;
		friend class buffer;
		friend class render_pass;
		friend class compute_pass;
		friend class detail::gpu_copy_pass;
		friend class ::mngl::two_d::mesh;
		friend class ::mngl::two_d::font;
		friend class ::mngl::two_d::renderer;
		friend class ::mngl::texture;
		friend class ::mngl::two_d::svg_object;

		[[nodiscard]] pass_lease begin_pass()
		{
			ensure_owner_thread();
			if (!handle) [[unlikely]]
			{
				throw std::logic_error("Cannot begin a GPU pass on an inactive command buffer");
			}
			if (m_active_pass_state && m_active_pass_state->active) [[unlikely]]
			{
				throw std::logic_error("Cannot begin a GPU pass while another pass is active");
			}

			auto state = std::make_shared<pass_state>();
			m_active_pass_state = state;
			return pass_lease(std::move(state));
		}

		void ensure_no_active_pass() const
		{
			if (m_active_pass_state && m_active_pass_state->active) [[unlikely]]
			{
				throw std::logic_error(
				    "Cannot submit, cancel, or replace a command buffer while a GPU pass is active");
			}
		}
		void on_completion(std::function<void(bool)> callback)
		{
			ensure_owner_thread();
			if (!handle) [[unlikely]]
			{
				throw std::logic_error("Cannot observe completion on an inactive command buffer");
			}
			m_completion_callbacks.emplace_back(std::move(callback));
		}

		void complete(bool submitted) noexcept
		{
			auto callbacks = std::move(m_completion_callbacks);
			m_completion_callbacks.clear();
			for (auto& callback : callbacks)
			{
				try
				{
					callback(submitted);
				}
				catch (...)
				{
					SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
					             "A GPU command buffer completion callback threw an exception");
				}
			}
		}

		template <typename T> void retain_resource(std::shared_ptr<T> resource)
		{
			ensure_owner_thread();
			if (!handle) [[unlikely]]
			{
				throw std::logic_error("Cannot retain a GPU resource on an inactive command buffer");
			}
			if (resource)
			{
				m_retained_resources.emplace_back(std::move(resource));
			}
		}

		static std::thread::id require_owner_thread(const command_buffer& cmd)
		{
			cmd.ensure_owner_thread();
			cmd.ensure_no_active_pass();
			return cmd.owner_thread;
		}

		[[nodiscard]] bool on_owner_thread() const noexcept
		{
			return owner_thread == std::this_thread::get_id();
		}

		void ensure_owner_thread() const
		{
			if (!on_owner_thread()) [[unlikely]]
			{
				throw std::logic_error("GPU command buffer may only be used on the thread that acquired it");
			}
		}

		void finish_noexcept() noexcept
		{
			if (!on_owner_thread())
			{
				complete(false);
				SDL_LogError(
				    SDL_LOG_CATEGORY_APPLICATION,
				    "GPU command buffer was destroyed on a thread other than the one that acquired it; "
				    "it was not canceled");
				return;
			}

			if (handle)
			{
				if (m_active_pass_state && m_active_pass_state->active)
				{
					SDL_LogError(
					    SDL_LOG_CATEGORY_APPLICATION,
					    "GPU command buffer was destroyed while a pass was active; it was not canceled");
					return;
				}
				auto* pending = std::exchange(handle, nullptr);
				dev = nullptr;
				const bool submit = std::exchange(m_swapchain_texture_acquired, false);
				const bool succeeded =
				    submit ? SDL_SubmitGPUCommandBuffer(pending) : SDL_CancelGPUCommandBuffer(pending);
				if (!succeeded)
				{
					SDL_LogError(
					    SDL_LOG_CATEGORY_APPLICATION, "Failed to %s GPU command buffer during cleanup: %s",
					    submit ? "submit command buffer after acquiring a swapchain texture" : "cancel",
					    SDL_GetError());
				}
				complete(submit && succeeded);
				m_device_owner.reset();
				m_retained_resources.clear();
			}
		}

		const std::thread::id owner_thread;
		std::optional<device> m_device_owner;
		std::shared_ptr<pass_state> m_active_pass_state;
		SDL_GPUCommandBuffer* handle = nullptr;
		SDL_GPUDevice* dev = nullptr;
		bool m_swapchain_texture_acquired = false;
		std::vector<std::shared_ptr<const void>> m_retained_resources;
		std::vector<std::function<void(bool)>> m_completion_callbacks;
	};
} // namespace mngl::gpu
