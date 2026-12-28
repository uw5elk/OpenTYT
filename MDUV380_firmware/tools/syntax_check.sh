#!/usr/bin/env bash
#
# Швидка СИНТАКСИЧНА перевірка коду прошивки звичайним хостовим gcc (x86), без
# ARM-тулчейну. Запускати з будь-якої теки:
#
#     MDUV380_firmware/tools/syntax_check.sh                 # усі файли application/source
#     MDUV380_firmware/tools/syntax_check.sh path/to/file.c  # лише вказані файли
#
# НАВІЩО ЦЕ ІСНУЄ
# ---------------
# Двічі поспіль (коміти 8aab1f5 і fd1ef9a) збірка CI падала через помилку, яку не
# можна побачити ані оком, ані перевіркою балансу дужок: у коментарі rctl_ua.h був
# текст "RCFG_*/RCTL_*", де послідовність "*/" передчасно ЗАКРИВАЛА блочний коментар,
# і компілятор переставав бачити цілий enum у файлі, що його підключав. Такі речі
# ловить тільки справжній прохід компілятора.
#
# Виявилось, що для цього НЕ потрібен ARM-тулчейн: CMSIS, HAL і FreeRTOS вендеровані
# прямо в цьому репозиторії, тож хостовому gcc бракує рівно одного заголовка з newlib
# (<reent.h>) -- і той підкладається заглушкою з tools/hoststub/. Прохід по всіх ~90
# файлах application/source займає секунди й не потребує нічого, крім gcc.
#
# МЕЖІ ЗАСТОСУВАННЯ -- ЧИТАТИ ОБОВ'ЯЗКОВО
# ---------------------------------------
# Це НЕ заміна справжній збірці. Тут -fsyntax-only і хостовий x86-gcc, тому:
#   * НЕ генерується код, не лінкується, не рахується розмір прошивки;
#   * розміри/вирівнювання типів і поведінка, залежна від цілі, ІНШІ, ніж на Cortex-M4;
#   * помилки лінкування (напр. відсутнє визначення функції) тут не видно.
# Перевіряє: синтаксис, оголошення/типи, помилки в коментарях, аргументи функцій,
# формати printf тощо -- тобто рівно той клас багів, що ламав CI.
# Остаточне слово завжди за збіркою arm-none-eabi-gcc у GitHub Actions.
#
# Набори прапорців нижче навмисно збігаються з УСІМА трьома робочими job'ами збірки
# в .github/workflows/build.yml (build ENABLE_AES=0, build ENABLE_AES=1, build-ukrainian).
#
# ЩЕ ОДНА ПРИЧИНА ІСНУВАННЯ (2026-09-18): раніше тут був ОДИН жорстко заданий набір
# defines -- саме конфігурація build-ukrainian (LANGUAGE_BUILD_UKRAINIAN завжди
# ввімкнено). Коміт 90097cc (попап потужності) додав у uiNotification.c безумовне
# звертання до currentLanguage->power -- поля, що існує в stringsTable_t лише під
# LANGUAGE_BUILD_UKRAINIAN. Ця перевірка його не спіймала: вона й сама завжди
# компілювала з тим самим прапорцем, тож job'и build(ENABLE_AES=0) і
# build(ENABLE_AES=1) впали в CI, а syntax_check.sh локально був зелений. Тепер
# перевірка проганяє КОЖЕН файл через ВСІ конфігурації матриці -- саме той клас
# розбіжності "поле існує лише в одній конфігурації" тепер ловиться тут, за секунди,
# без ARM-тулчейну.

set -u

FW_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$FW_DIR" || exit 1

CC="${CC:-gcc}"

if ! command -v "$CC" >/dev/null 2>&1; then
	echo "ПОМИЛКА: не знайдено компілятор '$CC'." >&2
	exit 2
fi

INCS=(
	-Itools/hoststub                 # заглушка <reent.h>, див. коментар у тому файлі
	-include tools/hoststub/host_compat.h  # прототипи newlib, яких немає в glibc (itoa)
	-I. -ICore/Inc
	-IDrivers/CMSIS/Device/ST/STM32F4xx/Include -IDrivers/CMSIS/Include
	-IDrivers/STM32F4xx_HAL_Driver/Inc -IDrivers/STM32F4xx_HAL_Driver/Inc/Legacy
	-IMiddlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc
	-IMiddlewares/ST/STM32_USB_Device_Library/Core/Inc
	-IMiddlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2
	-IMiddlewares/Third_Party/FreeRTOS/Source/include
	-IMiddlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F
	-IUSB_DEVICE/App -IUSB_DEVICE/Target -Iapplication/include
)

# Спільні для всіх трьох конфігурацій прапорці.
DEFS_COMMON=(
	-DUSE_HAL_DRIVER -DSTM32F405xx
	-DPLATFORM_MDUV380 -DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG
	-DGITVERSION=syntaxcheck
)

# Набори -- рівно ті самі прапорці, що й job'и збірки в build.yml. Порядок значення
# не має, але імена (перший стовпець у CONFIGS нижче) йдуть у звіт.
DEFS_AES0=("${DEFS_COMMON[@]}")                                            # build (ENABLE_AES=0)
DEFS_AES1=("${DEFS_COMMON[@]}" -DENABLE_AES)                               # build (ENABLE_AES=1)
DEFS_UA=("${DEFS_COMMON[@]}" -DENABLE_AES -DENABLE_DMR_DATA -DLANGUAGE_BUILD_UKRAINIAN)  # build-ukrainian
# 2026-09-19: "Переслухати" (callReplay.c/menuCallReplay.c, docs/recording-feasibility.md,
# сценарій A) -- прапорець сам по собі незалежний від ENABLE_AES/LANGUAGE_BUILD_UKRAINIAN
# (currentLanguage->call_replay* під власним #if ENABLE_CALL_REPLAY, за патерном
# messages/remote_control), але в CI (build.yml) УВІМКНЕНО лише разом із build-ukrainian --
# тож перевіряємо саме ту реальну комбінацію прапорців, а не окрему "голу" основу.
DEFS_CALLREPLAY=("${DEFS_UA[@]}" -DENABLE_CALL_REPLAY)                     # build-ukrainian + ENABLE_CALL_REPLAY
# 2026-10-05 (cleanup1): ENABLE_SMS_DIAG -- уся діагностика SMS (екрани «Діагностика» 2-4,
# перемикачі, знімок PDU, USB 0x93/0x94/0x95/0x97/0xB2/0xB3). У CI НЕ вмикається, тож без цієї
# конфігурації діагностичний код ніхто б не компілював і він тихо згнив би до наступного розбору.
DEFS_SMSDIAG=("${DEFS_CALLREPLAY[@]}" -DENABLE_SMS_DIAG)                    # build-ukrainian + CALL_REPLAY + ENABLE_SMS_DIAG
# 2026-10-05 (ui5): ті самі функції форка (AES + DMR_DATA + CALL_REPLAY), але АНГЛІЙСЬКОЮ. Без цієї
# конфігурації англійські відповідники рядків з languages/*_ua.h ніхто не компілював: з 8aab1f5
# у menuRCTLRemote.c бракувало RCTL_WAITING / RCTL_HINT_CANCEL / RCTL_ACK_AGE_FMT, і така збірка
# падала, а всі 6 конфігурацій вище були чисті.
DEFS_ENDATA=("${DEFS_COMMON[@]}" -DENABLE_AES -DENABLE_DMR_DATA -DENABLE_CALL_REPLAY)  # англійська + AES + DMR_DATA

DEFS_APRSPROBE=("${DEFS_CALLREPLAY[@]}" -DENABLE_APRS_RX_PROBE)             # build-ukrainian, як у CI з R2 (тимчасово)
DEFS_APRSPROBEEN=("${DEFS_ENDATA[@]}" -DENABLE_APRS_RX_PROBE)               # англійська + прапорець: екран має зникнути без помилок

# R8: справжній приймач APRS -- користувацька українська збірка (БЕЗ проби) і її англійський двійник
# (приймач має зникнути без помилок); окремо -- без AES/DMR_DATA (приймач без сховища «Повідомлення»).
DEFS_APRSRX=("${DEFS_CALLREPLAY[@]}" -DENABLE_APRS_RX)                     # build-ukrainian + ENABLE_APRS_RX (CI, користувацька)
DEFS_APRSRXEN=("${DEFS_ENDATA[@]}" -DENABLE_APRS_RX)                       # англійська + прапорець: приймач має зникнути
DEFS_APRSRXLITE=("${DEFS_COMMON[@]}" -DLANGUAGE_BUILD_UKRAINIAN -DENABLE_APRS_RX)   # українська БЕЗ AES/DMR_DATA + приймач

# R10: діагностична збірка CI (job build-diag) БЕЗ ENABLE_CALL_REPLAY -- «Режим APRS» тут тримає стан у статичній
# структурі в CCM, а не в позиченому буфері "Переслухати" (aprs_mode.c).
DEFS_APRSPROBENOCR=("${DEFS_UA[@]}" -DENABLE_APRS_RX_PROBE)                 # build-ukrainian + проба, без "Переслухати" (як у CI)

# R41: «Видалити канал» -- користувацька українська збірка CI (з ENABLE_CHANNEL_DELETE), її англійський двійник (меню й код мають зникнути без
# помилок: рядки живуть лише в українському блоці) і українська без AES/DMR_DATA.
DEFS_CHDEL=("${DEFS_APRSRX[@]}" -DENABLE_CHANNEL_DELETE)                    # build-ukrainian (CI) + ENABLE_CHANNEL_DELETE
DEFS_CHDELEN=("${DEFS_ENDATA[@]}" -DENABLE_CHANNEL_DELETE)                  # англійська + прапорець: фіча має зникнути
DEFS_CHDELLITE=("${DEFS_COMMON[@]}" -DLANGUAGE_BUILD_UKRAINIAN -DENABLE_CHANNEL_DELETE)  # українська БЕЗ AES/DMR_DATA + видалення

# R42: затримка відкриття шумодава (ENABLE_SQL_OPEN_DELAY) і перейменування зони (ENABLE_ZONE_RENAME). Користувацька українська збірка CI з обома прапорцями; англійський
# двійник (обидві фічі мають зникнути без помилок); українська БЕЗ AES/DMR_DATA/APRS_RX (затримка є, перейменування -- ні: воно потребує APRS_R21_NAMES);
# окремо кожен прапорець на користувацькій збірці (одна фіча не тягне іншу).
DEFS_R42=("${DEFS_CHDEL[@]}" -DENABLE_SQL_OPEN_DELAY -DENABLE_ZONE_RENAME)           # build-ukrainian (CI) + обидві фічі
DEFS_R42EN=("${DEFS_ENDATA[@]}" -DENABLE_SQL_OPEN_DELAY -DENABLE_ZONE_RENAME)        # англійська + прапорці: фічі мають зникнути
DEFS_R42LITE=("${DEFS_COMMON[@]}" -DLANGUAGE_BUILD_UKRAINIAN -DENABLE_SQL_OPEN_DELAY -DENABLE_ZONE_RENAME)   # українська БЕЗ AES/DMR_DATA/APRS_RX
DEFS_R42SQL=("${DEFS_APRSRX[@]}" -DENABLE_SQL_OPEN_DELAY)                            # лише затримка шумодава
DEFS_R42ZONE=("${DEFS_APRSRX[@]}" -DENABLE_ZONE_RENAME)                              # лише перейменування зони

# R43: редагування зон (ENABLE_ZONE_EDIT). Користувацька українська збірка CI з усіма фічами; англійський двійник (все має зникнути); українська БЕЗ AES/APRS_RX (немає
# ZONE_RENAME_ENABLED -> немає й ZONE_EDIT_ENABLED); редагування БЕЗ ENABLE_CHANNEL_DELETE (пункти швидкого меню незалежні); прапорець без перейменування (фіча зникає).
DEFS_R43=("${DEFS_R42[@]}" -DENABLE_ZONE_EDIT)                                       # build-ukrainian (CI) + усі фічі
DEFS_R43EN=("${DEFS_R42EN[@]}" -DENABLE_ZONE_EDIT)                                   # англійська + прапорці: фічі мають зникнути
DEFS_R43LITE=("${DEFS_R42LITE[@]}" -DENABLE_ZONE_EDIT)                               # українська БЕЗ AES/APRS_RX
DEFS_R43EDIT=("${DEFS_APRSRX[@]}" -DENABLE_ZONE_RENAME -DENABLE_ZONE_EDIT)           # редагування зон без видалення каналу
DEFS_R43NOREN=("${DEFS_APRSRX[@]}" -DENABLE_ZONE_EDIT)                               # редагування без перейменування: код має зникнути

# R44: єдиний розділ «Кодплаг» (ENABLE_CODEPLUG_MENU). Потребує ВСІХ трьох: ENABLE_CHANNEL_DELETE + ENABLE_ZONE_RENAME + ENABLE_ZONE_EDIT. Користувацька українська збірка CI;
# англійський двійник (розділ має зникнути); українська БЕЗ AES/APRS_RX; прапорець без видалення каналу й без редагування зон (розділу нема -- R41-R43 лишаються як були).
DEFS_R44=("${DEFS_R43[@]}" -DENABLE_CODEPLUG_MENU)                                   # build-ukrainian (CI) + розділ «Кодплаг»
DEFS_R44EN=("${DEFS_R43EN[@]}" -DENABLE_CODEPLUG_MENU)                               # англійська + прапорці: розділ має зникнути
DEFS_R44LITE=("${DEFS_R43LITE[@]}" -DENABLE_CODEPLUG_MENU)                           # українська БЕЗ AES/APRS_RX
DEFS_R44NODEL=("${DEFS_R43EDIT[@]}" -DENABLE_CODEPLUG_MENU)                          # без ENABLE_CHANNEL_DELETE: розділу нема
DEFS_R44NOEDIT=("${DEFS_R42[@]}" -DENABLE_CODEPLUG_MENU)                             # без ENABLE_ZONE_EDIT: розділу нема

# R58/R59: діагностика пробудження (ENABLE_WAKE_DIAG) і «Роумінг» (ENABLE_ROAM_RETRY; прототип R58 ENABLE_WAKE_HOP_TEST прибрано).
# ROAMDIAG -- та сама комбінація, що в CI-джобі build-ukrainian-roam-diag (UA + AES + DMR_DATA, БЕЗ CALL_REPLAY/APRS_RX/проби); ROAM -- ПОВНА користувацька збірка CI (як build-ukrainian) + роумінг, без журналу, як у CI-джобі
# build-ukrainian-roam; WAKEDIAG -- лише журнал без роумінгу (екрана журналу нема, USB 0xB7 є); ROAMEN -- англійські формати з обома прапорцями;
# ROAMBARE -- ROAM_RETRY на мінімальній збірці без AES/DMR_DATA (функція не залежить від них; dmrRctlIsInhibited там не викликається).
DEFS_ROAMDIAG=("${DEFS_UA[@]}" -DENABLE_WAKE_DIAG -DENABLE_ROAM_RETRY)               # build-ukrainian-roam-diag (CI)
DEFS_ROAM=("${DEFS_R44[@]}" -DENABLE_ROAM_RETRY)                                    # build-ukrainian-roam (CI): ПОВНА користувацька збірка + роумінг, без журналу
DEFS_WAKEDIAG=("${DEFS_UA[@]}" -DENABLE_WAKE_DIAG)                                   # лише журнал
DEFS_ROAMEN=("${DEFS_ENDATA[@]}" -DENABLE_WAKE_DIAG -DENABLE_ROAM_RETRY)             # англійська + обидва прапорці
DEFS_ROAMBARE=("${DEFS_COMMON[@]}" -DENABLE_ROAM_RETRY)                              # англійська без AES/DMR_DATA + ROAM_RETRY
# R64C: імена слотів AES-ключів (ENABLE_AES_KEY_NAMES). AESNAMES -- build-ukrainian (CI) + імена; ROAMAESNAMES -- build-ukrainian-roam (CI) + імена; AESNAMESEN -- англійська + прапорець (імен
# має не бути: спільний редактор лише в українській збірці); AESNAMESBARE -- прапорець без українського редактора (UA без APRS_RX/DMR_DATA ... коду нема).
DEFS_AESNAMES=("${DEFS_R44[@]}" -DENABLE_AES_KEY_NAMES)
DEFS_ROAMAESNAMES=("${DEFS_ROAM[@]}" -DENABLE_AES_KEY_NAMES)
DEFS_AESNAMESEN=("${DEFS_ENDATA[@]}" -DENABLE_AES_KEY_NAMES)
DEFS_AESNAMESBARE=("${DEFS_AES1[@]}" -DENABLE_AES_KEY_NAMES)
# R65B: редактор списків прийому (ENABLE_RXGROUP_EDIT). RXG -- build-ukrainian (CI) + списки; FULLUSER -- build-ukrainian-roam (CI) з усіма трьома прапорцями (імена ключів, списки, роумінг);
# RXGEN -- англійська з прапорцем (екрана нема); RXGBARE -- прапорець без ENABLE_CODEPLUG_MENU (RXGROUP_EDIT_ENABLED не визначається).
DEFS_RXG=("${DEFS_R44[@]}" -DENABLE_RXGROUP_EDIT)
DEFS_FULLUSER=("${DEFS_ROAM[@]}" -DENABLE_AES_KEY_NAMES -DENABLE_RXGROUP_EDIT -DENABLE_SAT_TONE_SYNC -DENABLE_VOLUME_LOW)   # R78: + «Мін.гучність» (як у CI)
# R147: прольоти від 10° (ENABLE_SAT_MIN_ELEVATION). SATMINEL -- користувацька конфігурація + прапорець; SATMINELBARE -- лише прапорець на типовій збірці.
DEFS_SATMINEL=("${DEFS_FULLUSER[@]}" -DENABLE_SAT_MIN_ELEVATION)
DEFS_SATMINELBARE=("${DEFS_COMMON[@]}" -DENABLE_SAT_MIN_ELEVATION)
# SFR-TEST (стендова збірка, USB 0xB8): на типовій основі й на повній користувацькій -- гачки в HR-C6000.c/trx.c/codec.c/usb_com.c.
DEFS_SFRTEST=("${DEFS_COMMON[@]}" -DSFR_ENABLED -DSFR_BENCH)          # CLEAN-7: стенд (make SFR_TEST=1)
DEFS_SFRTESTUSER=("${DEFS_FULLUSER[@]}" -DSFR_ENABLED -DSFR_BENCH)
DEFS_SFRUSER=("${DEFS_FULLUSER[@]}" -DSFR_ENABLED -DENABLE_PARROT)    # CLEAN-7: робочий SFR + Parrot без стенда (make ENABLE_SFR=1 ENABLE_PARROT=1)
# R77A: «Гучн. проба» -- користувацька конфігурація + прапорець (як у CI build-ukrainian-volprobe); англійська (пункт мусить зникнути без помилок); українська без APRS-приймача
DEFS_VOLPROBE=("${DEFS_FULLUSER[@]}" -DENABLE_VOLUME_PROBE)
DEFS_VOLPROBEEN=("${DEFS_ENDATA[@]}" -DENABLE_VOLUME_PROBE)
DEFS_VOLPROBEBARE=("${DEFS_UA[@]}" -DENABLE_VOLUME_PROBE)
# R88: ДІАГНОСТИКА сирого Talker Alias / GPS-блока LC (ENABLE_TA_DIAG). TADIAG -- як у CI build-ukrainian-tadiag (користувацька конфігурація + прапорець);
# TADIAGEN -- англійська з прапорцем (екран «TA diag» усе одно компілюється: мовних файлів він не чіпає); TADIAGBARE -- прапорець без AES/DMR_DATA.
DEFS_TADIAG=("${DEFS_FULLUSER[@]}" -DENABLE_TA_DIAG)
DEFS_TADIAGEN=("${DEFS_ENDATA[@]}" -DENABLE_TA_DIAG)
DEFS_TADIAGBARE=("${DEFS_AES0[@]}" -DENABLE_TA_DIAG)
# R91C: відстань і азимут до кореспондента (ENABLE_LC_DISTANCE). LCDIST -- користувацька конфігурація + прапорець; LCDISTEN -- англійська з прапорцем (APRS_RX нема -- код має
# лишитись мертвим); LCDISTBARE -- прапорець без AES/мови.
DEFS_LCDIST=("${DEFS_FULLUSER[@]}" -DENABLE_LC_DISTANCE)
DEFS_LCDISTEN=("${DEFS_ENDATA[@]}" -DENABLE_LC_DISTANCE)
DEFS_LCDISTBARE=("${DEFS_AES0[@]}" -DENABLE_LC_DISTANCE)
# R97: «Подвійний прийом» (ENABLE_DUAL_CHANNEL). DUALCH -- як у CI build-ukrainian (користувацька конфігурація + відстань + прапорець); DUALCHEN -- англійська з прапорцем
# (код має лишитись мертвим); DUALCHBARE -- українська з прапорцем без AES/роумінгу/APRS-приймача.
DEFS_DUALCH=("${DEFS_LCDIST[@]}" -DENABLE_DUAL_CHANNEL)
DEFS_DUALCHEN=("${DEFS_ENDATA[@]}" -DENABLE_DUAL_CHANNEL)
DEFS_DUALCHBARE=("${DEFS_UA[@]}" -DENABLE_DUAL_CHANNEL)
# R99-TONE: «Тон-відгук» (ENABLE_TONE_REPLY). TONE -- як у CI build-ukrainian (DUALCH + прапорець); TONEEN -- англійська з прапорцем (код мертвий);
# TONEBARE -- українська з прапорцем без AES/APRS/DW.
DEFS_TONE=("${DEFS_DUALCH[@]}" -DENABLE_TONE_REPLY)
DEFS_TONEEN=("${DEFS_ENDATA[@]}" -DENABLE_TONE_REPLY)
DEFS_TONEBARE=("${DEFS_UA[@]}" -DENABLE_TONE_REPLY)
# R106-SMSSTORE: сховище SMS у власному кільці секторів (ENABLE_SMS_STORE_FLASH, діє лише з AES + DMR_DATA). SMSF -- як у CI build-ukrainian
# (TONE + прапорець); SMSFEN -- англійська з AES/DMR_DATA (код діє, мовних рядків нема); SMSFBARE -- лише прапорець без AES (код мертвий).
DEFS_SMSF=("${DEFS_TONE[@]}" -DENABLE_SMS_STORE_FLASH)
DEFS_SMSFEN=("${DEFS_ENDATA[@]}" -DENABLE_SMS_STORE_FLASH)
DEFS_SMSFBARE=("${DEFS_COMMON[@]}" -DENABLE_SMS_STORE_FLASH)
# R107-CPSUSB: діагностичні USB-команди вимкнено (Makefile ENABLE_USB_DIAG=0 -> -DUSB_DIAG_OFF). USBOFF -- як CI build-ukrainian (SMSF + прапорець);
# USBOFFAES -- лише AES (0x86/0x8A/0x8B/0x92 зникають, решти й так нема); USBOFFEN -- англійська з AES/DMR_DATA. Решта конфігурацій -- з командами (ENABLE_USB_DIAG=1).
DEFS_USBOFF=("${DEFS_SMSF[@]}" -DUSB_DIAG_OFF)
DEFS_USBOFFAES=("${DEFS_AES1[@]}" -DUSB_DIAG_OFF)
DEFS_USBOFFEN=("${DEFS_ENDATA[@]}" -DUSB_DIAG_OFF)
# R114-STOCKDEV: девіація голосу після тону (ENABLE_TONE_DEV_FIX). TONEDEV -- як CI build-ukrainian (USBOFF + прапорець); TONEDEVEN -- англійська з прапорцем
# (без Тон-відгуку: спільні функції AT1846S доступні лише завдяки прапорцю); TONEDEVBARE -- лише прапорець на типовій збірці.
DEFS_TONEDEV=("${DEFS_USBOFF[@]}" -DENABLE_TONE_DEV_FIX)
DEFS_TONEDEVEN=("${DEFS_ENDATA[@]}" -DENABLE_TONE_DEV_FIX)
DEFS_TONEDEVBARE=("${DEFS_COMMON[@]}" -DENABLE_TONE_DEV_FIX)
# R119-FASTSCAN: швидкий спектр і швидкі кроки скану (ENABLE_FAST_SCAN). FASTSCAN -- як CI build-ukrainian (TONEDEV + прапорець);
# FASTSCANEN -- англійська збірка з даними DMR і прапорцем (без українського пункту «Відсів шуму»).
DEFS_FASTSCAN=("${DEFS_TONEDEV[@]}" -DENABLE_FAST_SCAN)
DEFS_FASTSCANEN=("${DEFS_ENDATA[@]}" -DENABLE_FAST_SCAN)
# R127 / R138-TAONLY: DMR-позиція в TA (ENABLE_DMR_POS). DMRPOS -- як CI build-ukrainian (FASTSCAN + прапорець); DMRPOSEN -- англійська з AES/DMR_DATA і прапорцем
# (не діє -- нема APRS_RX); DMRPOSBARE -- лише прапорець на типовій збірці (код мертвий).
DEFS_DMRPOS=("${DEFS_FASTSCAN[@]}" -DENABLE_DMR_POS)
DEFS_DMRPOSEN=("${DEFS_ENDATA[@]}" -DENABLE_DMR_POS)
DEFS_DMRPOSBARE=("${DEFS_COMMON[@]}" -DENABLE_DMR_POS)
# R132-POSCELLS: «Моя позиція» -- 8 комірок (ENABLE_POS_CELLS). POSCELLS -- як CI build-ukrainian (DMRPOS + прапорець); POSCELLSEN -- англійська з прапорцем (мертвий код);
# POSCELLSBARE -- лише прапорець на типовій збірці.
DEFS_POSCELLS=("${DEFS_DMRPOS[@]}" -DENABLE_POS_CELLS)
DEFS_POSCELLSEN=("${DEFS_ENDATA[@]}" -DENABLE_POS_CELLS)
DEFS_POSCELLSBARE=("${DEFS_COMMON[@]}" -DENABLE_POS_CELLS)
# R139-MENUGRID: головне меню плитками (ENABLE_MENU_GRID). MENUGRID -- як CI build-ukrainian (POSCELLS + прапорець); MENUGRIDEN -- англійська з AES/DMR_DATA;
# MENUGRIDBARE -- лише прапорець на типовій збірці (усі необов'язкові пункти меню відсутні).
DEFS_MENUGRID=("${DEFS_POSCELLS[@]}" -DENABLE_MENU_GRID)
DEFS_MENUGRIDEN=("${DEFS_ENDATA[@]}" -DENABLE_MENU_GRID)
DEFS_MENUGRIDBARE=("${DEFS_COMMON[@]}" -DENABLE_MENU_GRID)
# R145: читання регістрів безпеки (ENABLE_SECREG_FIX). SECREG -- як CI build-ukrainian (MENUGRID + прапорець); SECREGBARE -- лише прапорець.
DEFS_SECREG=("${DEFS_MENUGRID[@]}" -DENABLE_SECREG_FIX)
DEFS_SECREGBARE=("${DEFS_COMMON[@]}" -DENABLE_SECREG_FIX)
# R148-SATUI: новий вигляд екранів супутників (ENABLE_SAT_UI). SATUI -- як CI build-ukrainian; SATUIEN -- англійська (англійська гілка satui_ua.h); SATUIBARE -- лише прапорець.
DEFS_SATUI=("${DEFS_SECREG[@]}" -DENABLE_SAT_MIN_ELEVATION -DENABLE_SAT_UI)
DEFS_SATUIEN=("${DEFS_ENDATA[@]}" -DENABLE_SAT_UI)
DEFS_SATUIBARE=("${DEFS_COMMON[@]}" -DENABLE_SAT_UI)
# R149-QUICKGRID: швидке меню плитками (ENABLE_QUICK_GRID). QUICKGRID -- як CI build-ukrainian (SATUI + прапорець); QUICKGRIDUA -- мінімальна
# українська (без плиток головного меню й «Подвійного прийому» -- гілки #else); QUICKGRIDEN -- англійська (код вимкнено); QUICKGRIDBARE -- лише прапорець.
DEFS_QUICKGRID=("${DEFS_SATUI[@]}" -DENABLE_QUICK_GRID)
DEFS_QUICKGRIDUA=("${DEFS_UA[@]}" -DENABLE_QUICK_GRID)
DEFS_QUICKGRIDEN=("${DEFS_ENDATA[@]}" -DENABLE_QUICK_GRID)
DEFS_QUICKGRIDBARE=("${DEFS_COMMON[@]}" -DENABLE_QUICK_GRID)
# «Ефір» (2026-12-23): головний екран (ENABLE_EFIR=1). EFIR -- як релізна збірка CI (QUICKGRID + SFR + Parrot + прапорець).
DEFS_EFIR=("${DEFS_QUICKGRID[@]}" -DSFR_ENABLED -DENABLE_PARROT -DEFIR_ENABLED)
# Аудит 2026-12-28: YSF (ENABLE_YSF і всі його частини) досі перевіряла лише ARM-збірка CI. YSF -- як реліз (WIRES-X, VW, AMS, GM, підказки клавіш,
# назва каналу з клавіатури); YSFHS -- плюс Hotspot YSF; YSFBARE -- лише модем YSF без решти частин; YSFHS_5W -- реліз 5 Вт.
DEFS_YSFBARE=("${DEFS_EFIR[@]}" -DYSF_ENABLED -DENABLE_RODATA_AFTER_CODEC_LD)
DEFS_YSF=("${DEFS_YSFBARE[@]}" -DWIRESX_ENABLED -DYSF_VW_ENABLED -DYSF_AMS_ENABLED -DYSF_GM_ENABLED -DENABLE_KEY_HINTS -DENABLE_CH_NAME_MT)
DEFS_YSFHS=("${DEFS_YSF[@]}" -DHOTSPOT_YSF_ENABLED)
# R78: «Мін.гучність» (ENABLE_VOLUME_LOW). Основна -- у FULLUSER/VOLPROBE (разом з пробою). VOLLOWEN -- англійська з прапорцем (пункт мусить зникнути без помилок);
# VOLLOWBARE -- українська з прапорцем без решти; VOLLOWAPRS -- з APRS-приймачем (захист 0x44), без проби.
DEFS_VOLLOWEN=("${DEFS_ENDATA[@]}" -DENABLE_VOLUME_LOW)
DEFS_VOLLOWBARE=("${DEFS_UA[@]}" -DENABLE_VOLUME_LOW)
DEFS_VOLLOWAPRS=("${DEFS_APRSRX[@]}" -DENABLE_VOLUME_LOW)
DEFS_RXGEN=("${DEFS_ENDATA[@]}" -DENABLE_RXGROUP_EDIT)
DEFS_RXGBARE=("${DEFS_AES1[@]}" -DENABLE_RXGROUP_EDIT)
# R66D: тон супутника (ENABLE_SAT_TONE_SYNC). SATTONE -- build-ukrainian (CI) + прапорець; SATTONEEN -- англійська з прапорцем; SATTONEBARE -- лише прапорець на типовій збірці.
DEFS_SATTONE=("${DEFS_R44[@]}" -DENABLE_SAT_TONE_SYNC)
DEFS_SATTONEEN=("${DEFS_ENDATA[@]}" -DENABLE_SAT_TONE_SYNC)
DEFS_SATTONEBARE=("${DEFS_COMMON[@]}" -DENABLE_SAT_TONE_SYNC)

CONFIGS=(AES0 AES1 UA CALLREPLAY SMSDIAG ENDATA APRSPROBE APRSPROBEEN APRSRX APRSRXEN APRSRXLITE APRSPROBENOCR CHDEL CHDELEN CHDELLITE R42 R42EN R42LITE R42SQL R42ZONE R43 R43EN R43LITE R43EDIT R43NOREN R44 R44EN R44LITE R44NODEL R44NOEDIT ROAMDIAG ROAM WAKEDIAG ROAMEN ROAMBARE AESNAMES ROAMAESNAMES AESNAMESEN AESNAMESBARE RXG FULLUSER RXGEN RXGBARE SATTONE SATTONEEN SATTONEBARE VOLPROBE VOLPROBEEN VOLPROBEBARE TADIAG TADIAGEN TADIAGBARE LCDIST LCDISTEN LCDISTBARE VOLLOWEN VOLLOWBARE VOLLOWAPRS DUALCH DUALCHEN DUALCHBARE TONE TONEEN TONEBARE SMSF SMSFEN SMSFBARE USBOFF USBOFFAES USBOFFEN TONEDEV TONEDEVEN TONEDEVBARE FASTSCAN FASTSCANEN DMRPOS DMRPOSEN DMRPOSBARE POSCELLS POSCELLSEN POSCELLSBARE MENUGRID MENUGRIDEN MENUGRIDBARE SECREG SECREGBARE SATMINEL SATMINELBARE SATUI SATUIEN SATUIBARE QUICKGRID QUICKGRIDUA QUICKGRIDEN QUICKGRIDBARE AES0_5W AES1_5W UA_5W MENUGRID_5W SECREG_5W SATUI_5W QUICKGRID_5W SFRTEST SFRTESTUSER SFRUSER EFIR YSFBARE YSF YSFHS YSFHS_5W)

# R144-5W: збірка під 5 Вт (Makefile RADIO=5w) -- ті самі набори без PLATFORM_VARIANT_UV380_PLUS_10W. AES0_5W/AES1_5W -- голі збірки,
# UA_5W -- мінімальна українська, MENUGRID_5W -- повна користувацька (прапорці job build-ukrainian-5w).
for name in AES0 AES1 UA MENUGRID SECREG SATUI QUICKGRID YSFHS; do
	declare -n src_defs="DEFS_${name}" dst_defs="DEFS_${name}_5W"
	dst_defs=()
	for d in "${src_defs[@]}"; do
		[ "$d" = "-DPLATFORM_VARIANT_UV380_PLUS_10W" ] || dst_defs+=("$d")
	done
	unset -n src_defs dst_defs
done

# Щоб побачити попередження ВЛАСНОГО коду, запускай: SHOW_WARNINGS=1 ...
# Три класи помилок, які МАЮТЬ валити перевірку.
#
# Навіщо: 2026-09-04 ми прибрали небезпечний codeplugGetOpenGD77CustomData() з розрахунку
# "якщо злиття з upstream поверне виклик, збірка впаде". Негативний тест показав, що НЕ
# впала б: у C неявний виклик невідомої функції -- лише попередження, а -w його ковтав.
# Тобто перевірка мовчки пропускала б рівно той клас помилок, заради якого функцію й
# прибрали.
#
# ВАЖЛИВО: -w перебиває -Werror=... НЕЗАЛЕЖНО ВІД ПОРЯДКУ прапорців (перевірено на gcc
# 13.3: `gcc -w -Werror=implicit-function-declaration` мовчить). Тому в режимі за
# замовчуванням -w більше не використовується взагалі. Шум вендерованих HAL/CMSIS однаково
# не видно: цикл нижче друкує вивід лише коли там є 'error:' або коли SHOW_WARNINGS=1.
#   implicit-function-declaration -- виклик функції, якої компілятор не бачив;
#   implicit-int                  -- оголошення без типу;
#   int-conversion                -- мовчазна конверсія вказівник <-> ціле.
WARN_FLAGS=()
if [ "${SHOW_WARNINGS:-0}" = "1" ]; then
	WARN_FLAGS=(-Wall)
fi
WARN_FLAGS+=(-Werror=implicit-function-declaration -Werror=implicit-int -Werror=int-conversion)

if [ "$#" -gt 0 ]; then
	FILES=("$@")
else
	mapfile -t FILES < <(find application/source -name '*.c' | sort)
fi

failed=0
total=0

for cfg in "${CONFIGS[@]}"; do
	declare -n cfg_defs="DEFS_${cfg}"
	for f in "${FILES[@]}"; do
		total=$((total + 1))
		out="$("$CC" -fsyntax-only -std=gnu11 "${WARN_FLAGS[@]}" "${INCS[@]}" "${cfg_defs[@]}" "$f" 2>&1)"
		if printf '%s' "$out" | grep -q 'error:'; then
			failed=$((failed + 1))
			echo "=== ПОМИЛКА [$cfg]: $f"
			printf '%s\n' "$out" | grep -A 2 'error:' | head -20
		elif [ -n "$out" ] && [ "${SHOW_WARNINGS:-0}" = "1" ]; then
			echo "--- попередження [$cfg]: $f"
			printf '%s\n' "$out" | head -20
		fi
	done
	unset -n cfg_defs
done

echo
echo "Перевірено файлів: $total (× ${#CONFIGS[@]} конфігурації: ${CONFIGS[*]}), з помилками: $failed"

if [ "$failed" -ne 0 ]; then
	echo "СИНТАКСИЧНА ПЕРЕВІРКА НЕ ПРОЙДЕНА -- ці помилки зламають і збірку CI."
	exit 1
fi

echo "Синтаксична перевірка пройдена (нагадування: це не заміна ARM-збірці в CI)."
exit 0
