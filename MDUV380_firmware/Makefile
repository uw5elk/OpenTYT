# Auto-generated Makefile to build OpenGD77 MD-UV390 PLUS 10W firmware
# (mirrors STM32CubeIDE config MDUV380_10W_PLUS_FW). arm-none-eabi-gcc.
# R144-5W: модель рації. RADIO=10w (типово) -- MD-UV390 Plus 10W; RADIO=5w -- MD-UV380/390 5 Вт (без
# PLATFORM_VARIANT_UV380_PLUS_10W: інші піни підсвітки й перемикача PA, інші коефіцієнти калібрування). Кожна модель
# збирається у СВІЙ каталог, тому об'єкти різних моделей не змішуються.
RADIO ?= 10w
ifeq ($(RADIO),10w)
TARGET   = openuv380-10w
BUILD    = build
RADIO_DEFS = -DPLATFORM_VARIANT_UV380_PLUS_10W
else ifeq ($(RADIO),5w)
TARGET   = openuv380-5w
BUILD    = build-5w
RADIO_DEFS =
else
$(error RADIO=$(RADIO): невідома модель рації, дозволено лише RADIO=10w (типово) або RADIO=5w)
endif
CROSS    = arm-none-eabi-
CC       = $(CROSS)gcc
OBJCOPY  = $(CROSS)objcopy
SIZE     = $(CROSS)size

CPU   = -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
ENABLE_AES ?= 0
GITVERSION := $(shell git rev-parse --short HEAD 2>/dev/null || echo UNKNOWN)
DEFS  = -DGITVERSION=$(GITVERSION) -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 $(RADIO_DEFS) -DNDEBUG
INCS  = -I. -ICore/Inc \
        -IDrivers/CMSIS/Device/ST/STM32F4xx/Include -IDrivers/CMSIS/Include \
        -IDrivers/STM32F4xx_HAL_Driver/Inc -IDrivers/STM32F4xx_HAL_Driver/Inc/Legacy \
        -IMiddlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc \
        -IMiddlewares/ST/STM32_USB_Device_Library/Core/Inc \
        -IMiddlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 \
        -IMiddlewares/Third_Party/FreeRTOS/Source/include \
        -IMiddlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F \
        -IUSB_DEVICE/App -IUSB_DEVICE/Target -Iapplication/include

ifeq ($(ENABLE_AES),1)
DEFS += -DENABLE_AES
endif

ifeq ($(ENABLE_DMR_DATA),1)
DEFS += -DENABLE_DMR_DATA
endif

# Діагностика SMS (cleanup1, 2026-10-05): екрани «Діагностика» 2-4, перемикачі, знімок PDU,
# лічильники, USB 0x93/0x94/0x95/0x97/0xB2/0xB3. Лише для розборів; у CI НЕ вмикати.
# Має сенс тільки разом з ENABLE_AES=1 ENABLE_DMR_DATA=1.
ifeq ($(ENABLE_SMS_DIAG),1)
DEFS += -DENABLE_SMS_DIAG
endif

# R107-CPSUSB (В4): діагностичні USB-команди (usb_com.c 0x86, 0x8A, 0x8B, 0x91, 0x92, 0x98-0x9A, лічильники 0x9B) і кільце захоплення
# dmr_rctl_cap.c. Типово УВІМКНЕНО (ENABLE_USB_DIAG ?= 1) -- усі збірки, крім користувацької, лишаються байт-у-байт як були.
# Користувацька збірка CI (build-ukrainian) передає ENABLE_USB_DIAG=0 -> -DUSB_DIAG_OFF: ці коди отримують звичайну відповідь '-',
# а з 0x9B лишається тільки кабельне розблокування RCTL (рішення власника, claude/r107-cpsusb-decisions.md). CPS цих команд не вживає.
ENABLE_USB_DIAG ?= 1
ifeq ($(ENABLE_USB_DIAG),0)
DEFS += -DUSB_DIAG_OFF
endif

# R58: діагностика пробудження ретранслятора -- журнал сеансів (час до AWAKEN/FAILED, кількість пакетів WAKE_1),
# пункт «Журнал пробудж.» і USB-команда 0xB7 (tools/wake_diag.py). Лише діагностична збірка; у користувацьких НЕ вмикати.
# Потребує ENABLE_AES=1 ENABLE_DMR_DATA=1. З R59 пункт живе в меню «Роумінг» (menuRoam.c; раніше -- «Повідомлення»), тож без
# ENABLE_ROAM_RETRY=1 журнал збирається, читається по USB, але на екрані його нема.
ifeq ($(ENABLE_WAKE_DIAG),1)
ifneq ($(ENABLE_AES),1)
$(error ENABLE_WAKE_DIAG=1 потребує ENABLE_AES=1 і ENABLE_DMR_DATA=1)
endif
ifneq ($(ENABLE_DMR_DATA),1)
$(error ENABLE_WAKE_DIAG=1 потребує ENABLE_AES=1 і ENABLE_DMR_DATA=1)
endif
DEFS += -DENABLE_WAKE_DIAG
endif

# R59: «Роумінг» -- пункт головного меню і автоперехід на наступний канал зі СПИСКУ РОУМІНГУ (канали з прапорцем ROAMING), коли
# ретранслятор не відповів на пробудження під утримуваним PTT (R57 §2-§3, прототип R58 -- ENABLE_WAKE_HOP_TEST -- прибрано).
# Не залежить від ENABLE_WAKE_DIAG (журнал лише додає в меню пункт і стрибки в записи сеансів). Функція за замовчуванням ВИМКНЕНА
# в самій рації (меню «Роумінг»). У звичайній користувацькій збірці поки НЕ вмикати: RAM/CCM/прошивка -- за звітом CI (tools/mem_report.py).
ifeq ($(ENABLE_ROAM_RETRY),1)
DEFS += -DENABLE_ROAM_RETRY
endif

# Faster ANALOG scanning: adds sub-30 ms steps (20/15/10/6 ms) to the existing
# "Scan dwell time" setting, selectable on the radio and via CHIRP. Digital scanning is
# unchanged (it takes the larger of this and its own DMR timeslot minimum). It is a user-facing
# feature flag, so that a build without it is not changed by it (the default build is the fork's base image, not stock OpenGD77).
ifeq ($(ENABLE_FAST_SCAN),1)
DEFS += -DENABLE_FAST_SCAN
endif

# R127 / R138-TAONLY: DMR-позиція -- лише в TA голосового виклику («TA Tx = APRS/Обидва»), обмеження «не частіше N хв або нова
# позиція», група «DMR-позиція» у «APRS -> Налаштування». Діє лише разом з ENABLE_DMR_DATA, ENABLE_AES і ENABLE_APRS_RX в
# українській збірці (DMR_POS у functions/dmr_pos_cfg.h); без них прапорець нічого не змінює.
ifeq ($(ENABLE_DMR_POS),1)
DEFS += -DENABLE_DMR_POS
endif

# R132-POSCELLS: «Моя позиція» -- 8 комірок у «Інфо рації -> Локація» (єдине джерело позиції для супутників, відстані й усіх маяків); координати слотів APRS
# і оверрайд «Позиція» не діють (functions/pos_cells_cfg.h). Діє лише в українській збірці з APRS_RX; без цього прапорець нічого не змінює.
ifeq ($(ENABLE_POS_CELLS),1)
DEFS += -DENABLE_POS_CELLS
endif

# R139-MENUGRID: головне меню плитками 4x2 замість списку (menuDisplayMenuList.c, menu_grid.h). Лише MENU_MAIN_MENU; без прапорця -- список, як був.
ifeq ($(ENABLE_MENU_GRID),1)
DEFS += -DENABLE_MENU_GRID
endif

# Українська мова інтерфейсу: окремий кириличний шрифт (HX8353E_charset_UA.h)
# + скомпільований у прошивку ukrainian.h замість "User"-слоту, що звично
# пишеться CPS. Той самий підхід, що й LANGUAGE_BUILD_JAPANESE. Стандартний
# HX8353E_charset.h цим прапорцем не зачіпається -- інші мови (польська,
# чеська і т.д.) від нього не залежать.
ifeq ($(LANGUAGE_UKRAINIAN),1)
DEFS += -DLANGUAGE_BUILD_UKRAINIAN
endif

# SFR-TEST (етап 0 плану SFR-ретранслятора): ЛИШЕ СТЕНДОВА збірка. Під час прийому DMO-виклику рація в кожному
# вільному слоті коротко передає (тільки на 50/250 мВт, антена -- еквівалент навантаження) і рахує втрачені та
# зіпсовані кадри AMBE. Вмикання й лічильники -- USB CPS 0xB8 (tools/sfr_test.py), сама вимикається через 10 хв.
# Без прапорця збірка байт-у-байт як була. НЕ для ефіру й НЕ для користувачів.
# CLEAN-7: SFR_TEST=1 -- стенд (усі проби, лічильники, USB 0xB8): -DSFR_ENABLED -DSFR_BENCH.
# ENABLE_SFR=1 -- лише робочий SFR-ретранслятор (плитка «Ретрансляція», REPEAT + COPY), без стенда: -DSFR_ENABLED.
# YSF етап 0 (2026-12-24), лише стенд: запис «FM-копії» HR-C6000 на ПК і тестова передача YSF DN (USB 0xB9,
# tools/ysf_probe.py). Код за кодеком (.sfr_test_text), тож потрібен ENABLE_RODATA_AFTER_CODEC=1. Без прапорця -- без змін.
ifeq ($(ENABLE_YSF_PROBE),1)
ifneq ($(ENABLE_RODATA_AFTER_CODEC),1)
$(error ENABLE_YSF_PROBE=1 потребує ENABLE_RODATA_AFTER_CODEC=1)
endif
DEFS += -DENABLE_YSF_PROBE -DENABLE_RODATA_AFTER_CODEC_LD
endif

# YSF етап 1 (2026-12-24): режим каналу YSF (C4FM DN), DG-ID, прийом через FM-копію HR-C6000, передача physical layer.
# Код -- після кодека (секція .sfr_test_text), тож потрібен ENABLE_RODATA_AFTER_CODEC=1. Без прапорця -- байт-у-байт як було.
ifeq ($(ENABLE_YSF),1)
ifneq ($(ENABLE_RODATA_AFTER_CODEC),1)
$(error ENABLE_YSF=1 потребує ENABLE_RODATA_AFTER_CODEC=1)
endif
ifeq ($(ENABLE_EFIR),1)
DEFS += -DYSF_ENABLED -DENABLE_RODATA_AFTER_CODEC_LD
ifeq ($(ENABLE_YSF_DIAG),1)
DEFS += -DYSF_DIAG
endif
# WIRES-X (2026-12-25): керування вузлом з рації -- інфо, підключення за номером, від'єднання (екран за довгим 0 на каналі YSF)
ifeq ($(ENABLE_WIRESX),1)
DEFS += -DWIRESX_ENABLED
endif
# VW (2026-12-25): голос YSF повної швидкості, кодек з RadioFoundry (application/source/imbe, MIT/ISC), код за кодеком AMBE
ifeq ($(ENABLE_YSF_VW),1)
DEFS += -DYSF_VW_ENABLED
endif
# AMS (2026-12-26): на каналі YSF чути й звичайний FM (звук із копії приймача, без перемикання чипа)
ifeq ($(ENABLE_YSF_AMS),1)
DEFS += -DYSF_AMS_ENABLED
endif
# Діагностика спектра (2026-12-27, лише пробні збірки): два службові рядки стану прослуховування на місці частоти VFO
ifeq ($(ENABLE_SWEEP_DIAG),1)
DEFS += -DSWEEP_DIAG
endif
# Group Monitor (2026-12-26): маяки учасників групи (FT1D тощо) -- в «Останніх абонентах» з позначкою GM і відстанню. Потрібен ENABLE_WIRESX (збирач даних)
ifeq ($(ENABLE_YSF_GM),1)
DEFS += -DYSF_GM_ENABLED
endif
# Hotspot у YSF (2026-12-28, його прохання): MMDVMHost / Pi-Star передає й приймає кадри YSF через модем YSF рації
ifeq ($(ENABLE_HOTSPOT_YSF),1)
DEFS += -DHOTSPOT_YSF_ENABLED
endif
# Рівень звуку (2026-12-26, лише пробна збірка): середній рівень мови і пік останнього прийому, дБ від повної шкали -- замість частоти
ifeq ($(ENABLE_YSF_LEVEL),1)
DEFS += -DYSF_LEVEL
endif
else
$(error ENABLE_YSF=1 потребує ENABLE_EFIR=1)
endif
endif

ifeq ($(SFR_TEST),1)
DEFS += -DSFR_ENABLED -DSFR_BENCH
else ifeq ($(ENABLE_SFR),1)
DEFS += -DSFR_ENABLED
endif

# "Переслухати": кільцевий буфер CCM з останніми ~30 с прийнятого RX DMR-голосу на
# ВІДКРИТИХ каналах (docs/recording-feasibility.md, сценарій A). Захоплення -- один
# memcpy у задачі hrc6000TaskFunction (не в перериванні), відтворення -- тим самим
# кодек-шляхом, що й голосові підказки. Незалежний від ENABLE_AES/ENABLE_DMR_DATA --
# сама фіча про AES не знає нічого, крім "пропустити кадри активного дешифрування".
# Типово вимкнено -- звичайна збірка без змін.
ifeq ($(ENABLE_CALL_REPLAY),1)
DEFS += -DENABLE_CALL_REPLAY
endif

# R41: «Видалити канал» у швидкому меню каналу (SK1 + зелена на екрані каналу). Діє лише разом з LANGUAGE_UKRAINIAN=1 (рядки меню живуть у
# українському мовному блоці). Незалежний від ENABLE_AES/ENABLE_DMR_DATA. Типово вимкнено -- звичайна збірка без змін.
ifeq ($(ENABLE_CHANNEL_DELETE),1)
DEFS += -DENABLE_CHANNEL_DELETE
endif

# R42: затримка відкриття шумодава FM (Опції рації) і перейменування зони (список «Зони», клавіша «#»). Діють лише разом з LANGUAGE_UKRAINIAN=1; перейменування зони
# -- ще й з ENABLE_APRS_RX (редактор назви й правила хвоста 0x00 живуть у збірці APRS_R21_NAMES). Незалежні одне від одного й від ENABLE_AES/ENABLE_DMR_DATA.
# Типово вимкнено -- звичайна збірка без змін.
ifeq ($(ENABLE_SQL_OPEN_DELAY),1)
DEFS += -DENABLE_SQL_OPEN_DELAY
endif
ifeq ($(ENABLE_ZONE_RENAME),1)
DEFS += -DENABLE_ZONE_RENAME
endif
# 2026-12-25: назва каналу в «Деталях каналу» набирається як повідомлення (multitap з кирилицею, «#» -- режим), а не стоковим латинським набором
ifeq ($(ENABLE_CH_NAME_MT),1)
DEFS += -DENABLE_CH_NAME_MT
endif
# 2026-12-26: підказки клавіш значками -- усі «ТАК / НІ», «OK», «Закрити» і «Нове повідомлення» (зелена -> дія, червона -> відміна)
ifeq ($(ENABLE_KEY_HINTS),1)
DEFS += -DENABLE_KEY_HINTS
endif

# R43: редагування зон з рації -- «Додати канал», «Вийняти із зони», «Нова зона», «Видалити зону» (без ENABLE_CODEPLUG_MENU -- у швидкому меню каналу й списку «Зони»; з ним -- у розділі «Кодплаг»). Потребує ENABLE_ZONE_RENAME (назва нової зони
# набирається тим самим редактором) і тому діє лише в українській збірці з ENABLE_APRS_RX. Типово вимкнено -- звичайна збірка без змін.
ifeq ($(ENABLE_ZONE_EDIT),1)
DEFS += -DENABLE_ZONE_EDIT
endif

# R44: єдиний розділ «Кодплаг» у головному меню (Канали / Зони / Контакти) замість окремих входів R41-R43 (швидке меню каналу, «#» і «Нова зона» у списку зон). Потребує ВСІХ трьох
# прапорців вище (ENABLE_CHANNEL_DELETE, ENABLE_ZONE_RENAME, ENABLE_ZONE_EDIT) -- без якогось із них розділу нема, а R41-R43 лишаються як були. Додає й каскад видалення контакту
# (канали з цим контактом -> «Немає»). Типово вимкнено -- звичайна збірка без змін.
ifeq ($(ENABLE_CODEPLUG_MENU),1)
DEFS += -DENABLE_CODEPLUG_MENU
endif

# R64C: імена слотів AES-ключів (показ у списку ключів, «#» -- перейменувати; ім'я лежить у стоковому записі таблиці ключів). Потребує ENABLE_AES і українську збірку з
# multitap. Типово вимкнено -- збірки ENABLE_AES=* без прапорця байт-у-байт як були.
ifeq ($(ENABLE_AES_KEY_NAMES),1)
DEFS += -DENABLE_AES_KEY_NAMES
endif
# R65B: редактор списків прийому з рації (створити/перейменувати/склад/видалити). Потребує ENABLE_CODEPLUG_MENU (+ENABLE_CHANNEL_DELETE/ZONE_EDIT) і українську збірку; без прапорця збірка не змінюється.
ifeq ($(ENABLE_RXGROUP_EDIT),1)
DEFS += -DENABLE_RXGROUP_EDIT
endif
# R66D: тон передачі супутника перераховується при зміні набору 1/2/3 (стокове OpenGD77 виставляє його лише при виборі супутника). Без прапорця збірка не змінюється.
ifeq ($(ENABLE_SAT_TONE_SYNC),1)
DEFS += -DENABLE_SAT_TONE_SYNC
endif
# R147: прольоти супутників з максимальним кутом нижче 10° не показуються. Без прапорця збірка не змінюється.
ifeq ($(ENABLE_SAT_MIN_ELEVATION),1)
DEFS += -DENABLE_SAT_MIN_ELEVATION
endif
# R148-SATUI: новий вигляд чотирьох екранів супутників (список, радар, проліт, головний), відлік і короткий сигнал на LOS
# (menuSatelliteScreen.c, functions/satellite_ui.h). Лише кольоровий 160x128 (MD-UV390); без прапорця збірка не змінюється.
ifeq ($(ENABLE_SAT_UI),1)
DEFS += -DENABLE_SAT_UI
endif

# R2/R3 (2026-10-09/10), ТИМЧАСОВО: діагностичний екран «APRS проба» (Опції рації, останній
# пункт): прийом APRS з I2S від HR-C6000 -- демодулятор AFSK 1200 + AX.25, лічильники кадрів для
# 6 варіантів регістрів кодека, розгортка фону (docs/aprs-rx-feasibility.md, розділи 6-7). Екран є
# лише в українській збірці. У CI ввімкнено ЛИШЕ в build-ukrainian; прибрати після експериментів
# (STATUS.md). Типова збірка без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_APRS_RX_PROBE),1)
DEFS += -DENABLE_APRS_RX_PROBE
endif

# R77A (2026-10-12), ТИМЧАСОВО: діагностичний екран «Гучн. проба» (Опції рації, останній пункт): додаткове ослаблення звуку нижче мінімуму
# потенціометра -- DMR множником відліків перед I2S, FM -- AT1846S 0x44. Нічого не зберігається, усе скидається при виході. Лише українська
# збірка UV380 Plus 10W; у CI -- окрема діагностична робота, НЕ в build-ukrainian. Типова збірка без прапорця -- байт-у-байт без змін.
# R78: «Мін.гучність» -- постійний тихий нижній рівень гучності (лише українська збірка, UV380 Plus 10W; код сам вимикається в інших). Увімкнено в CI у основній українській збірці.
ifeq ($(ENABLE_VOLUME_LOW),1)
DEFS += -DENABLE_VOLUME_LOW
endif

# R97: «Подвійний прийом» по каналах кодплага (A = поточний канал, B = закріплений; custom-data блок 18). Лише українська збірка UV380
# (сам код вимикається в інших). У CI ввімкнено в основній українській збірці. Типова збірка без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_DUAL_CHANNEL),1)
DEFS += -DENABLE_DUAL_CHANNEL
endif

# R99-TONE: «Тон-відгук» -- після закриття шумодава FM рація відповідає тоном (частота/тривалість/затримка -- custom-data блок 19). Лише українська
# збірка UV380 (код сам вимикається в інших). У CI ввімкнено в основній українській збірці. Типова збірка без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_TONE_REPLY),1)
DEFS += -DENABLE_TONE_REPLY
endif

# Parrot (2026-12-22): DMR-папуга -- записує прийнятий DMR-виклик (кільце «Переслухати») і передає його назад. Потрібні ENABLE_CALL_REPLAY,
# українська збірка з плитками головного меню й ENABLE_RODATA_AFTER_CODEC (код лежить за кодеком). Без прапорця збірка без змін.
ifeq ($(ENABLE_PARROT),1)
DEFS += -DENABLE_PARROT
endif

# «Ефір» (2026-12-22..23): головний екран каналу/VFO (кольорові фішки, великий контакт/частота), у тому ж стилі «Подвійний прийом» / Dual Watch,
# ввід частоти, скан VFO і спектр. Лише українська збірка; без прапорця -- стокові екрани.
ifeq ($(ENABLE_EFIR),1)
ifeq ($(LANGUAGE_UKRAINIAN),1)
DEFS += -DEFIR_ENABLED
endif
endif

# R150-VIVID: яскраві типові теми день/ніч (themeInitToDefaultValues, «Скинути тему»), лише українська збірка. Збережену тему користувача не чіпає.
# Типова збірка без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_VIVID_THEME),1)
DEFS += -DENABLE_VIVID_THEME
endif

# R149-QUICKGRID: швидке меню плитками 3x3 на утримання зеленої (фільтри, TS/субтон, скан CC/тонів, Канал -> VFO / Новий канал, маяк APRS / Tx <-> Rx,
# Talkaround / Rx -> Tx, VOX, яскравість, тема); решта старого списку -- цифра 0. Лише українська збірка UV380 (код сам вимикається в інших). Типова збірка без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_QUICK_GRID),1)
DEFS += -DENABLE_QUICK_GRID
endif

# R114-STOCKDEV: після тону (1750 Гц, CW ID, маяк APRS, «Тон-відгук») девіація голосу 0x59[15:6] повертається до значення таблиці смуги (стокова
# вада: лишалась 0x40), а 1750 Гц і CW ID -- з девіацією каналу. Типова збірка без прапорця -- байт-у-байт без змін. У CI -- у build-ukrainian.
ifeq ($(ENABLE_TONE_DEV_FIX),1)
DEFS += -DENABLE_TONE_DEV_FIX
endif

# R145: читання регістрів безпеки SPI-флеш (заводське калібрування) без зайвого блока 256 Б.
# CLEAN-5: малий розбір десяткових чисел (functions/numparse.c) замість strtod()/atof() з libc у gps.c і satellite.c -- прибирає
# з прошивки strtod/mprec/gdtoa (~10 КБ коду до кодека). Без прапорця збірка байт-у-байт та сама.
ifeq ($(ENABLE_LITE_NUMPARSE),1)
DEFS += -DENABLE_LITE_NUMPARSE
endif

ifeq ($(ENABLE_SECREG_FIX),1)
DEFS += -DENABLE_SECREG_FIX
endif

# R106-SMSSTORE: сховище SMS DMR у власному кільці секторів SPI-флешу (0x48000..0x4FFFF) замість custom-data блока 7. Діє лише разом з
# ENABLE_AES і ENABLE_DMR_DATA (functions/sms_flash_store.h). У CI ввімкнено в основній українській збірці. Без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_SMS_STORE_FLASH),1)
DEFS += -DENABLE_SMS_STORE_FLASH
endif

ifeq ($(ENABLE_VOLUME_PROBE),1)
DEFS += -DENABLE_VOLUME_PROBE
endif

# R88: ДІАГНОСТИКА сирого Talker Alias і GPS-блока LC (екран «TA diag», останній пункт «Опцій рації»). Лише окрема діагностична
# збірка (CI: build-ukrainian-tadiag), НЕ в build-ukrainian. Нічого не пише у кодплаг/флеш. Типова збірка без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_TA_DIAG),1)
DEFS += -DENABLE_TA_DIAG
endif

# R91C: відстань і азимут до кореспондента за GPS-блоком LC 0x08 (замість Maidenhead у шапці виклику, коли задана своя позиція). Діє лише разом з ENABLE_APRS_RX
# (формат відстані -- aprsRxFormatGeo) і українською збіркою. Типова збірка без прапорця -- байт-у-байт без змін.
ifeq ($(ENABLE_LC_DISTANCE),1)
DEFS += -DENABLE_LC_DISTANCE
endif

# R8 (2026-10-11): справжній фоновий приймач APRS (aprs_rx.c) -- користувацька українська збірка.
# На каналі APRS (аналоговий FM, RX-частота == частота APRS із налаштувань APRS) слухає ефір
# у фоні й показує станції (Опції рації -> «APRS станції»), банер при прийомі та повідомлення
# нам («Повідомлення»). ENABLE_APRS_RX_PROBE ВКЛЮЧАЄ приймач (діагностична збірка: проба + приймач).
# Типова збірка без прапорців -- байт-у-байт без змін.
ifeq ($(ENABLE_APRS_RX),1)
DEFS += -DENABLE_APRS_RX
endif

# APRS-fix N3: відкат смуги маяка на 12,5 кГц -- `make ... ENABLE_APRS_RX=1 APRS_TX_BW_25K=0` (типово 25 кГц, див. aprs.h). Без цього параметра нічого не додається.
ifdef APRS_TX_BW_25K
DEFS += -DAPRS_TX_BW_25K=$(APRS_TX_BW_25K)
endif

CFLAGS  = $(CPU) $(DEFS) $(INCS) -Os -g3 -ffunction-sections -fdata-sections -Wall -MMD -MP
LDSCRIPT = STM32F405VGTX_FLASH.ld
# R63C: ТЕСТОВА збірка -- .rodata ПІСЛЯ блока кодека (див. шапку STM32F405VGTX_FLASH_RODATA_AFTER_CODEC.ld). Без прапорця лінкер-скрипт і .bin ті самі.
ifeq ($(ENABLE_RODATA_AFTER_CODEC),1)
LDSCRIPT = STM32F405VGTX_FLASH_RODATA_AFTER_CODEC.ld
endif
LDFLAGS = $(CPU) -T$(LDSCRIPT) --specs=nano.specs -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map -lc -lm -lnosys

C_SRCS   = $(shell find Core Drivers Middlewares USB_DEVICE application -name *.c ! -name languages_builder.c ! -name *_template.c)
ASM_SRCS = Core/Startup/startup_stm32f405vgtx.s
ASM_SRCS_S = $(shell find application -name *.S)
OBJS = $(addprefix $(BUILD)/,$(C_SRCS:.c=.o)) $(addprefix $(BUILD)/,$(ASM_SRCS:.s=.o)) $(addprefix $(BUILD)/,$(ASM_SRCS_S:.S=.o))
DEPS = $(OBJS:.o=.d)

.DEFAULT_GOAL := all
LINKERDATA_BIN = application/source/linkerdata/codec_bin_section_1.bin
$(LINKERDATA_BIN):
	@chmod +x tools/codec_cleaner.Linux
	cd application/source/linkerdata && ../../../tools/codec_cleaner.Linux -C

$(BUILD)/application/source/dmr_codec/codec_bin.o: $(LINKERDATA_BIN)

all: $(BUILD)/$(TARGET).bin $(BUILD)/$(TARGET).hex

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.s
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -c $< -o $@

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(CPU) -I. -Iapplication -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS)
	$(CC) $(OBJS) $(LDFLAGS) -o $@
	$(SIZE) $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/$(TARGET).hex: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

clean:
	rm -rf $(BUILD)

-include $(DEPS)
