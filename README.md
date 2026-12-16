# Immersive Animated Helmets

Вихідний код **AnimatedHelmets.dll** для Skyrim Special Edition, версія **1.0.0 RC1**.

Персонаж знімає шолом у місті, несе його під лівою рукою й надягає за містом. Бонуси спорядження зберігаються. Коротке натискання **H** перемикає стан вручну.

[Код плагіна](src/Plugin.cpp) · [Підтримувані версії гри](src/Versions.h) · [Тести](tests/)

## Збірка DLL

Потрібні Windows x64, Visual Studio 2022 з C++ та Windows SDK із C++/WinRT. Скрипт шукає редакцію Community. Для іншої редакції задай `VSROOT` як шлях до каталогу Visual Studio.

1. Скопіюй `include` і `src` з [CommonLibSSE-NG](https://github.com/Zzyxz/CommonLibSSE-NG/tree/d4ee41104c391ac4e19093c97c3a76138bf6b55a/extern/CommonLibSSE) у `vendor\CommonLibSSE`.
2. Так само скопіюй `include` і `src` зі [spdlog 1.15.3](https://github.com/gabime/spdlog/tree/v1.15.3) у `vendor\spdlog`.
3. У корені репозиторію виконай `build.cmd`. Результат з’явиться у `build\AnimatedHelmets.dll`.

Для залежностей в інших каталогах задай `COMMONLIB_SOURCE` і `SPDLOG_SOURCE` до запуску. Після зміни залежностей почни з чистого каталогу `build`. [Дані руху для обох скелетів](src/ElbowData.h) уже входять до коду.

## Перевірки без запуску Skyrim

- `build.cmd test` перевіряє рухи, відображення шолома, переходи між локаціями та налаштування. Достатньо інструментів Visual Studio.
- Для додаткових перевірок задай `AH_LIBRARY` як шлях до каталогу з файлами Address Library для всіх восьми версій гри. Виконай `build.cmd runtimes` для перевірки таблиць адрес. Після збірки DLL виконай `build.cmd loadtest` для перевірки ініціалізації плагіна з імітацією служб SKSE. Для цього тесту потрібен Python 3.

Це репозиторій коду DLL. Ігровий пакет із меню MCM постачається окремо. Перевірки поза грою не підтверджують проходження ігрових тестів RC1.

[Умови використання сторонніх бібліотек](THIRD_PARTY_NOTICES.txt)
