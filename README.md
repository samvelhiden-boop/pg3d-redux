# Pixel Gun 3D: Redux

**Тестовая версия:** возможны вылеты и потеря прогресса.

Фанатский мод для Pixel Gun 3D **23.1.3** (Android, arm64): новый баланс оружия, умные боты, рабочие режимы, клан на своём телефоне, онлайн через Photon Cloud.

**Установка:** открой страницу-установщик этого репозитория (GitHub Pages) с телефона и выбери свой оригинальный APK 23.1.3 (268411). Страница добавит в него мод прямо в браузере. Файлов игры в репозитории нет.

- Обычную Pixel Gun 3D нужно сначала удалить, вместе с ней удалится её прогресс на телефоне.
- Все начинают с нуля, ничего не выдаётся.
- Друзья между игроками пока не работают: для них нужен общий сервер.

Мод основан на [OLD PIXEL GUN 3D ONLINE PROJECT](https://github.com/SMH01-MOD-NEXT/OLD-PIXEL-GUN-3D-ONLINE-PROJECT) и распространяется под GPLv3 (`LICENSE`); сторонние компоненты перечислены в `THIRD_PARTY_NOTICES.md`. Код изменён в проекте Redux в 2026 году.

## Сборка

Нужны JDK 17, Android SDK, NDK 27.3.13750724, CMake 3.31.5 и Gradle 8.11.1:

    gradle :opg3d:assembleRelease -PPHOTON_APP_ID=<свой Photon AppID>
    python tools/release/repack.py <оригинальный.apk> <libopg3d.so> unsigned.apk

Затем `zipalign -p 4` и `apksigner` со своим ключом. Патч для страницы делает `tools/release/make_patch.py`.

Неофициальный некоммерческий проект, не связан с Cubic Games.
