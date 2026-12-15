# TASK-002 – Reproducible LVGL application and visual validation

A supervisor előzetesen elfogadta a TASK-001 jelentést és jóváhagyta a statikus glibc 2.43 használatát. Egyelőre nem szükséges musl vagy uClibc-ng.

## 1. Korábbi eredmények megőrzése
- A feature/initial-assessment branch alapján hozz létre feature/lvgl-smoke-test branchet.
- A TASK-001 tesztprogramjainak forrásait és fordítási utasításait helyezd el a tests/ megfelelő alkönyvtáraiban.
- Az eredeti három C tesztprogram maradjon változatlan.
- A korábbi LVGL képernyőkép a reports/ könyvtárba kerülhet, ha nem tartalmaz személyes adatot; erre külön engedélyt kapsz.

## 2. Reprodukálható build
- A sikeresen tesztelt LVGL-verziót pontos commitazonosítóval rögzítsd.
- Ne másold be az LVGL teljes forrását; készíts reprodukálható letöltési és fordítási eljárást.
- Makefile: build, deploy, run, stop, clean célok.
- Dokumentáld a függőségeket és licenceket.
- Statikus glibc linkelés.

## 3. Interaktív alkalmazás
Angol nyelvű, 480 × 800 pixeles felület:
- Samsung YP-G70 – Native Linux fejléc
- LVGL verziószám
- Folyamatos futásidő-számláló
- Nagy PRESS ME gomb és gombnyomásszámláló
- RESET és EXIT gomb

Framebuffer paraméterek ioctl segítségével, ne hardcode-old.
Vizsgáld a tényleges érintési eseményeket; a BTN_TOUCH hirdetett képessége önmagában nem bizonyíték.
EVIOCGRAB engedélyezett a teszt idejére. Biztosítsd a felszabadítást normál és rendellenes leállításkor; dokumentáld az ADB vészleállítást.

## 4. Tesztelés
- Ellenőrizd a fordítást, natív futtatást és framebuffer tartalmát.
- Készíts reprodukálható framebuffer-visszaolvasó eszközt.
- A fizikai vizuális és érintési teszthez kérd a felhasználó közreműködését.
- Emberi visszaigazolás nélkül ne jelöld sikeresnek a fizikai kijelző és gombok működését.

## 5. Korlátozások
- Nincs root, Android rendszerfájl-módosítás, rendszerszolgáltatás-leállítás, firmware- vagy partíciómódosítás.
- Ne kerüld meg a kijelző energiagazdálkodásának jogosultsági korlátozásait.
- Ne kezdj más fejlesztési feladatba.
- Tartsd be a HERMES_WORKING_RULES.md szabályait.

## 6. Jelentés
Angol nyelvű jelentés: reports/TASK-002_lvgl_smoke_test.md.
Minden új forráskód, build script, konfiguráció és ellenőrzéshez szükséges dokumentáció kerüljön a GitHubra.
Commit és push után ne merge-eld a branchet.
Add meg a vizuális teszt pontos indítási és leállítási parancsait.
Állj meg és várj a supervisor döntésére.

A válasz utolsó sora kizárólag KÉSZ legyen sikeres feladat és push után, egyébként ELAKADT.
