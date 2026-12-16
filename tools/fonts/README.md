# Archangelsk

Исходный TrueType-шрифт для интерфейса AIMonitor.

- Файл: `Archangelsk.ttf` (Archangelsk Regular, 51 884 байта)
- Автор: Podobin Free Font, 2005 — `Copyright (c) Podobin Free Font, 2005`.
- Условия: free font (бесплатный шрифт автора, без OFL/OFL-подобной лицензии).
- Источник: https://www.wfonts.com/font/archangelsk
  (прямая ссылка: https://static.wfonts.com/download/data/2015/11/11/archangelsk/Archangelsk%20font.ttf)
- SHA-256: `8ce867bf441b551b09cc5a8290e1c4d1aa64c03b94171c8af52b5a43358ac9eb`
- Метрики: unitsPerEm 1000, ascender 780, descender -220, 266 глифов.
- Покрытие: Basic Latin, Latin-1, кириллица (0x410–0x44F, Ё/ё), пунктуация
  (—, –, …, «», №, ·, ±, °, € и т.п.).
- Особенность: декоративный капс-стиль — строчные буквы заменены уменьшенными
  прописными (small caps).

В прошивку сам TTF не попадает: `tools/gen_fonts.py` рендерит его в растровые
VLW-наборы, которые лежат в `src/font_archangelsk.h`.

Если проект будет распространяться коммерчески, уточните условия у автора
шрифта.
