# RuSwitcher for Windows v1.2.1 (Native x64 C++20)

Срочное исправление переключения раскладки и конвертации по **двойному нажатию `Ctrl`**.

## Что исправлено в v1.2.1

1. **Устранена гонка `WH_KEYBOARD_LL` vs `GetAsyncKeyState` (основная причина):**
   - Низкоуровневый хук `keyboard_proc` отправлял событие второго отпускания `VK_LCONTROL` / `VK_RCONTROL` в поток UI **до возврата `CallNextHookEx`**.
   - Поток UI успевал вызвать `convert_or_undo()` (а также `convert_line()` / `change_case()`), когда `GetAsyncKeyState(VK_CONTROL) & 0x8000` ещё не сбросился, и `if (physical_modifiers_down()) return;` молча отбрасывал двойное нажатие `Ctrl`.
   - Добавлен `wait_physical_modifiers_up(60)` (ожидание освобождения клавиши-модификатора с шагом 2 мс до 60 мс вместо мгновенного отказа).
2. **Убран двойной вызов `convert_selection()` в `convert_or_undo()`:**
   - При пустом буфере и отсутствии выделения проверка выделения больше не выполняется дважды за одно нажатие.
3. **Универсальный откат Stage 3 в `switch_layout()`:**
   - Если `WM_INPUTLANGCHANGEREQUEST` и `ActivateKeyboardLayout` не смогли переключить раскладку в современном окне Windows 11 (WinUI/UWP/Electron/Chromium), Stage 3 теперь отправляет системную комбинацию смены раскладки из `HKCU\Keyboard Layout\Toggle` не только для терминалов, но и для любого незащищённого окна (после `wait_physical_modifiers_up(40)`).
4. **Отзывчивость и диагностика:**
   - Окно двойного тапа расширено с `380` до `450` мс (ближе к системному двойному клику Windows `500` мс).
   - На `kTriggerMessage` добавлено немедленное обновление индикатора раскладки в трее (`g_tray->update_indicator()`).
   - Добавлено логирование событий двойного тапа и результата `switch_layout_direct()`.
