# Миграция на единый C++23 API

В v0.2.6 RC таблицы и журнал могут использовать `table_options` с прокруткой и закреплением, `next_header_row()` для своей шапки и `for_each_visible_row()` для одинаковых по высоте строк. Canvas поддерживает `track_drag()` и `fill_linear_gradient()`. Переходы по времени доступны из `interpolation.hpp`.

Если приложение получает отдельные события ввода, `key_chord::matches()` проверяет сочетание в порядке событий, а `window::set_text_input()` управляет текстовым вводом по фокусу окна. Для чтения запроса ImGui в том же кадре вызывайте `imgui_context::wants_text_input()` после закрытия scope кадра.

Смену палитры и выбор системного шрифта можно перенести на `imgui_context::set_theme()` и `imgui_compat::select_system_font()`. Для замены файла по пути из диалога или сохранения сеанса используйте `write_file_atomically()` с байтами или прежним сериализатором потока.

`input::delta_time()` теперь возвращает полное измеренное время между кадрами без
внутреннего ограничения до `0.1` секунды; на первом кадре возвращается `0.0`. Если
приложение рассчитывало на прежний предел, ограничьте значение самостоятельно перед
обновлением симуляции. При одном SDL-окне запрос закрытия продолжает завершать цикл
`input::next_frame()`. При нескольких окнах запрос становится оконным событием и сам
по себе не завершает цикл; приложение может закрыть конкретное окно или вызвать
`input::request_quit()`.

`color::rgb_uint()` исправлен на `0xRRGGBB`; `rgba_uint()` сохраняет `0xRRGGBBAA`.
HEX-конструктор отвергает частично распознанные строки, пробелы, знак и `0x`.
Формат вывода `color` теперь хранится отдельно в каждом потоке. Вместо записи в
удалённое общее поле `color::formats::last_format` применяйте манипулятор к нужному
потоку, например `out << color::formats::hex << value`.
У `rectangle` касание границ считается пересечением, как у SDL float rectangles;
пустые области не расширяют union. `enclosing_points(points, clip)` игнорирует
точки за пределами clip, вместо пересечения общего bounding box с clip.
Методы draw, bind и uniform в `gpu::render_pass` больше не объявлены `noexcept`:
пустой, завершённый или перемещённый проход сообщает `std::logic_error`, вместо
передачи недействительного handle в SDL. Данные uniform передаются в SDL command
buffer, а не в render-pass handle.

`two_d::text_draw_options::wrap_width` задаёт автоматический перенос строкового
`text` в координатах сцены; `0.0f` его отключает. Поле добавлено в конец
options-структуры, поэтому прежние агрегатные инициализаторы сохраняют порядок.
`text_document` остаётся построчным и не принимает ненулевую ширину переноса.

`sprite_animation` проигрывает последовательность регионов атласа текстур с индивидуальной
длительностью кадра. Она обновляется явно через `update(delta_seconds)`, по умолчанию
зациклена и может работать один раз через `playback_mode::once`. Метод `apply_to(sprite)`
меняет источник спрайта, сохраняя его положение и оформление.

`action_map::save_profile(path)` и `load_profile(path)` сохраняют привязки в
версионированном таб-разделённом файле MNGL. Загрузка проверяет весь профиль до
замены общей карты; уже созданные `input_context` получают новые привязки. Файлы
профиля не сохраняют состояние контекста.

`process::child_process::close_stdin()` закрывает pipe-ввод и отправляет EOF:
вызывайте его после последнего `write_stdin()`, если процесс читает до конца ввода.
У ImGui-виджета `button` используйте getter `is_small()` вместе с `set_small()`.
Совместимый `small()` сохранён, но Windows RPC headers могут определять одноимённый макрос.
`gpu::texture::has_usage(a | b)` теперь требует оба флага; для проверки любого
из них используйте `has_usage(a) || has_usage(b)`.

Новые примеры используют `snake_case`. Для старых имён типов сохранены aliases:
`Input → input`, `ActionMap → action_map`, `InputContext → input_context`,
`Frame2D → frame_2d`, `Process → child_process`, `Storage → store`,
`TitleStorage → title_storage`, `UserStorage → user_storage`, `FileStorage → file_storage`,
`async_io::Queue → queue`, `async_io::Request → request`.

Для синхронного сценария поверх async I/O используйте `queue::wait(request)`: он возвращает
`request_outcome` со статусными метаданными и данными чтения в одном `std::expected`.
Старый `queue::wait(timeout)` и snapshot `request::result()` сохраняются для циклов опроса.

В аудио v1: `Sound → sound`, `Music → music`, `VoiceHandle → voice_handle`,
`PlayOptions → play_options`, `Bus → bus`, `AudioErrorCode → error_code`, `AudioError → error`.
В аудио v2 добавлены `RecordingDevice`, `CaptureOptions`, `CaptureSession`,
`AudioStreamFormat`, `AudioStream` и `Position3D`; доступны их snake_case имена.
Старые вызовы `play_options` остаются совместимыми: поле `position` добавлено
после существующих полей. `audio_stream::write()` принимает interleaved `float`
samples, а активный поток теперь необходимо остановить через его `voice_handle`.
Старые имена событий также сохранены aliases (`windowResized → window_resized` и т. п.).
Поля событий MNGL используют `window_id`, `device_id`, `content_scale` и другие snake_case
имена. Поля сырых SDL events не изменяются.
`mngl::poll_events()` теперь удаляет из SDL-очереди события, которые он прокачал; если приложению
нужны сырые SDL events, сначала заберите их собственным циклом, затем вызывайте MNGL для доставки
типизированных callbacks. Не ожидайте, что после `poll_events()` те же события останутся в SDL.

Обычные операции аудио и путей теперь возвращают результат напрямую и бросают исключение
при ошибке. Для прежнего `std::expected`-контракта добавьте `try_` к имени операции:
`audio::try_load_sound`, `audio::try_play`, `paths::try_user_data_directory` и т. д.

`graphics_pipeline::raw()` и `graphics_shader::raw()` дают доступ к SDL handle;
прежний `handle()` остаётся совместимым. `dialog::request` поддерживает `ready()` и
`result()`; прежний `poll()` остаётся снимком результата.

`error.hpp` и `runtime.hpp` позволяют подключить базовый слой без логгера, GLM и image API.
Старые глобальные имена доступны через `utilities.hpp`; новый код использует `mngl::`.
Публичные модульные заголовки больше не включают `utilities.hpp` транзитивно. Если старый
код полагался на глобальные aliases или макросы после одного `window.hpp`/`input.hpp`, добавьте
явный `#include <MNGL/utilities.hpp>` либо замените имя на его вариант в `mngl::`.
Заголовок визуализации деревьев находится в `extras/tree_renderer.hpp`; прежний
`tree_renderer.hpp` перенаправляет include для совместимости.

Опечатка `window::flags::resizeable` исправлена на `resizable`; поле нужно переименовать
в пользовательском исходнике. Методы цветов и геометрии получили snake_case имена
(`from_hsv`, `to_hsl`, `intersection_point`, `intersects_line`, `union_with`); старые
вызовы сохраняются wrappers. `current_view()` — основной getter; `get_view()` сохранён.
`mngl::log` и `mngl::logger` заменяют глобальный `logger` и тип `Logger`, которые
пока доступны через `logger.h`/`utilities.hpp` для совместимости. Новый код подключает
`logger.hpp`. `runtime::ensure()` заменяет ручную проверку `SDL_Runtime`.
Глобальные scene-culling и dirty-region настройки переехали в `mngl::gpu`; прежние
`mngl::two_d::enable_*`/`disable_*` функции остаются совместимыми обёртками.
`gpu::device::wait()` теперь бросает при отказе; `try_wait()` возвращает `expected<void, sdl_error>`.

`updatable` имеет стабильную идентичность в update registry и больше не копируется и
не перемещается. Копирование/перемещение производных объектов следует задавать на уровне
их полезных данных, сохраняя отдельную регистрацию каждого живого объекта.
Хеш цвета использует стандартные хеши float без глобальных `COLOR_HASH_*` переключателей;
для собственного алгоритма передайте hasher в контейнер.
`gpu::default_shader_format` заменяет использование `MNGL_DEFAULT_SHADER_FORMAT` в новом коде.

`gpu::device` теперь можно копировать: копии совместно владеют одним SDL GPU device. Обёртки,
созданные с `gpu::device`, удерживают его состояние и могут пережить исходную переменную устройства.
Перегрузки, принимающие сырой `SDL_GPUDevice*`, остаются заимствующими и требуют, чтобы вызывающий
сам обеспечил время жизни устройства. `command_buffer` больше не отправляет команды из деструктора:
добавьте явный `submit()` там, где команды должны выполниться; для отказа от них используйте `cancel()`.

`color::blends::normal(foreground, background)` теперь возвращает straight-alpha цвет, как ожидает
`mngl::color`. Если старый код трактовал результат как premultiplied и передавал его напрямую в
следующее смешивание, удалите такую дополнительную premultiply-интерпретацию. Для GPU/API, которым
нужны premultiplied пиксели, сначала сделайте копию результата и вызовите на ней `premultiply()`.

`clipboard::set_data()` вызывает provider максимум один раз для каждого MIME-типа в рамках
одного предложения и сохраняет первый результат до очистки или замены предложения. Если
приложение раньше рассчитывало выдавать меняющиеся данные через один provider, установите
новое предложение повторным вызовом `set_data()` после изменения данных.

HLSL reflection больше не принимает исходники с `#include`, условными директивами и макросами:
MNGL не запускал preprocessor и мог строить неверный layout из исходного текста. Передавайте
подготовленный HLSL. Если layout задаётся вручную, укажите resource counts и отключите reflection;
для compute bytecode без reflection передайте `compute_threadgroup_size` и не передавайте исходник.
Отражённые resource slots теперь соответствуют нумерации SDL отдельно для каждого вида ресурса.
HLSL `t`-регистры shared между texture и read-only buffer, а `u`-регистры shared между
writable texture и buffer; абсолютные регистры каждого набора должны идти подряд от нуля.

## SVG

Для SVG доступны короткие GPU-пути: `svg_object::upload(device)` отправляет собственную загрузку,
а `svg_sprite::from_file(device, path)` загружает файл и возвращает готовый drawable. Перегрузка
`upload(device, command_buffer)` сохранена для приложений, которым нужно объединить загрузку SVG с
другими GPU-командами.

Точность кривых SVG по умолчанию задаётся в координатах SVG через `svg_load_options::curve_tolerance`.
Для допуска в экранных пикселях задайте `svg_load_options::view_tessellation` при загрузке или
вызовите `svg_object::sync_view()` после изменения view или размера render target, затем повторите
GPU-загрузку объекта.

Для ссылок `<image>` на соседние файлы доступна опция `svg_load_options::allow_external_images`;
встроенные PNG, JPEG и WebP можно загружать напрямую. `geometry_count()` считает область с маской
или фильтром одной частью верхнего уровня. SVG hit testing включается через
`svg_load_options::hit_testable` до загрузки CPU-объекта или создания GPU-спрайта; поле
`hit_test_path_entry::svg_element` указывает элемент, в который попало событие.
