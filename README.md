# HNKNTA2 Hub — Windows x64

Нативная C++ Win32-версия `HNKNTA2 Hub` (v1.1) для **Windows x64** на базе **Microsoft Edge WebView2** (SDK `1.0.1518.46`, последняя ветка с поддержкой Windows 7 / 8 / 8.1).

> Android-версия сохранена в ветке `main` и не затрагивается. Эта ветка (`windows`) содержит только Windows x64 проект.

## Возможности

- Работает с `https://nikita2.pp.ua/` **без изменений на стороне сайта**.
- Один компактный файл `HNKNTA2-Hub-win64.exe` (статическая линковка CRT `/MT` и `WebView2LoaderStatic.lib` — `.NET` и `VC++ Redistributable` не нужны).
- **Автоматическая установка WebView2 Runtime** с проверкой цифровой подписи Microsoft (`Authenticode`, издатель `Microsoft Corporation`):
  - На **Windows 7 / 8 / 8.1** показывает предупреждение о рисках безопасности устаревшей ОС и Chromium 109 с кнопками **Да / Нет**.
  - Если нажать **Нет** — сообщает, что без компонента приложение не может работать, и закрывается после **ОК**.
  - Если нажать **Да** — скачивает официальный Microsoft Evergreen Bootstrapper (`https://go.microsoft.com/fwlink/p/?LinkId=2124703`, автоматически ставит v109 на Win 7/8/8.1 и актуальную версию на Win 10/11), проверяет подпись и запускает установку.
  - Если WebView2 уже стоит на **Windows 7 / 8 / 8.1** — один раз запрашивает подтверждение риска (сохраняется в `%LOCALAPPDATA%\HNKNTA2Hub\state.ini`).
- **Двухуровневый офлайн-режим:**
  1. Профиль WebView2 (`%LOCALAPPDATA%\HNKNTA2Hub\WebView2\`) — HTTP-кэш, куки, `localStorage`, IndexedDB, Service Worker.
  2. Локальный офлайн-кэш приложения (`%LOCALAPPDATA%\HNKNTA2Hub\OfflineCache\`) — сохраняет успешные `GET 200` ответы `https://nikita2.pp.ua/` (до 4 МБ на ресурс, общий лимит 50 МБ, уважает `Cache-Control: no-store`) и отдаёт их при отсутствии сети. При первом запуске без интернета показывает тёмную страницу `#09090b` с кнопкой «Повторить попытку».
- **JS-мост `window.AndroidApp.share(title, text, url)`** (только на `https://nikita2.pp.ua` / `*.nikita2.pp.ua`): открывает нативное окно выбора действия («Копировать ссылку», «Копировать всё», «Открыть в Telegram»).
- **Горячие клавиши:** `F5` / `Ctrl+R` (обновить), `Alt+←` / боковая кнопка мыши (назад), `Alt+→` (вперёд), `F11` (полный экран).
- Тёмная тема `#09090b` (на Windows 10/11 — тёмная строка заголовка через DWM).

## Предупреждение о безопасности для Windows 7 / 8 / 8.1

- Windows 7, 8 и 8.1 сняты с официальной поддержки Microsoft (обновления безопасности ОС не выходят).
- Последняя совместимая версия движка — **WebView2 Runtime 109** (`109.0.1518.140`, январь 2023). Он содержит накопленные с 2023 года незакрытые уязвимости Chromium/V8/WebView2.
- На **Windows 10 и Windows 11** автоматически используется актуальный автообновляемый **Evergreen WebView2 Runtime**.
- Для чистой **Windows 7 SP1** при ошибках скачивания или проверки подписи могут понадобиться системные обновления:
  - **KB3140245** (поддержка TLS 1.2)
  - **KB3033929** (проверка цифровых подписей SHA-256)

## Улучшения безопасности относительно Android-версии

- Только **HTTPS** внутри окна (убран аналог `usesCleartextTraffic="true"`).
- Отключён доступ веб-страницы к локальным файлам (`file://`).
- Строгая проверка хоста (`nikita2.pp.ua` / `*.nikita2.pp.ua`) вместо `url.contains(...)`.
- Белый список схем для внешних ссылок: `https`, `http`, `tg`, `mailto`.
- Проверка `origin`, лимиты длины и строгая валидация URL для сообщений `window.AndroidApp.share(...)`.

## Сборка

### GitHub Actions (рекомендуется)
Workflow [`.github/workflows/build.yml`](.github/workflows/build.yml) запускается на `windows-2022` при push в ветку `windows` или вручную (`workflow_dispatch`):
1. Скачивает NuGet-пакет `Microsoft.Web.WebView2 1.0.1518.46`.
2. Собирает `Release x64` через CMake + MSVC (`/MT`).
3. Запускает юнит-тесты `url_policy_test` и `offline_cache_test`.
4. Публикует артефакт `HNKNTA2-Hub-win64-v1.1` (`HNKNTA2-Hub-win64.exe`).

### Локальная сборка тестов (Linux / macOS / Windows)
```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

### Локальная сборка приложения (Windows x64)
```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DWEBVIEW2_SDK_DIR="C:\path\to\Microsoft.Web.WebView2.1.0.1518.46"
cmake --build build --config Release
```