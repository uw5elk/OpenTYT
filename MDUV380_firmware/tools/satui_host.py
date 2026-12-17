# -*- coding: utf-8 -*-
"""satui_host.py -- R148-SATUI: СПРАВЖНІЙ код малювання екранів супутників (блок SATELLITE_UI_ENABLED з menuSatelliteScreen.c і
functions/satellite_ui.h), зібраний gcc на хості. Дисплей, озвучка й звук -- заглушки, що пишуть кожен виклик у журнал; журнал
відтворюється на screen_sim.Display (ті самі примітиви, що в HX8353E_display.c). Цим користуються test_r148satui.py і screen_views.py.

Траєкторія (satelliteCalculateForDateTimeSecs) -- вигадана: азимут рівномірно, висота синусом. Решта -- з прошивки."""
import atexit, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
APP = os.path.join(FW, "application")
SCREEN_C = os.path.join(APP, "source", "user_interface", "menuSatelliteScreen.c")
sys.path.insert(0, HERE)
import screen_sim as sim  # noqa: E402

BEGIN = "#if defined(SATELLITE_UI_ENABLED)\n// R148-SATUI: новий вигляд"
END = "#endif // SATELLITE_UI_ENABLED\n"

PRELUDE = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <time.h>
#include "functions/satellite_ui.h"

#define DISPLAY_SIZE_X 160
#define DISPLAY_SIZE_Y 128
#define SCREEN_LINE_BUFFER_SIZE 17
#define NUM_PASSES_TO_DISPLAY_ON_LIST_SCREEN 6
#define NUM_SATELLITES 25
#define NUM_SATELLITE_PREDICTIONS 15
#define SMETER_S0 (-129)
#define SMETER_S9 (-93)
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#define deg2rad(deg) M_PI / 180.0 * deg
#define BUTTON_SK1 1
typedef uint32_t time_t_custom;
typedef enum { FONT_SIZE_1 = 1, FONT_SIZE_1_BOLD, FONT_SIZE_2, FONT_SIZE_3, FONT_SIZE_4 } ucFont_t;
typedef enum { PREDICTION_RESULT_NONE, PREDICTION_RESULT_OK, PREDICTION_RESULT_LIMIT, PREDICTION_RESULT_TIMEOUT } predictionResult_t;
typedef struct { time_t_custom satelliteAOS, satelliteLOS; int16_t satelliteMaxElevation; time_t_custom satellitePassDuration; predictionResult_t valid; } satellitePass_t;
typedef struct { uint32_t numPasses, listDisplayPassSearchStartIndex, selectedPassNumber; satellitePass_t passes[NUM_SATELLITE_PREDICTIONS]; } satellitePredictions_t;
typedef struct { uint32_t rxFreq, txFreq; } satellite_txRxFreqs;
typedef struct { char name[17]; satellitePredictions_t predictions; } satelliteData_t;
typedef struct { int elevation, azimuth, elevationAsInteger, azimuthAsInteger; satellite_txRxFreqs freqs[3]; } satelliteResults_t;
typedef enum { SATELLITE_VOICE_FREQ = 0, SATELLITE_APRS_FREQ, SATELLITE_OTHER_FREQ } satelliteFreq_t;
typedef struct { int buttons; uint32_t time; } uiEvent_t;
#define SATELLITE_PREDICTION_LEVEL_TIME_EL_AND_AZ 1
enum { SATELLITE_SCREEN_ALL_PREDICTIONS_LIST = 0, SATELLITE_SCREEN_SELECTED_SATELLITE, SATELLITE_SCREEN_SELECTED_SATELLITE_POLAR, SATELLITE_SCREEN_SELECTED_SATELLITE_PREDICTION };
enum { AUDIO_PROMPT_MODE_SILENT = 0, AUDIO_PROMPT_MODE_BEEP, AUDIO_PROMPT_MODE_VOICE_LEVEL_1, AUDIO_PROMPT_MODE_VOICE_THRESHOLD = AUDIO_PROMPT_MODE_VOICE_LEVEL_1 };
#define ALARM_TYPE_SATELLITE 1
#define UI_TX_SCREEN 7
#define PROMPT_SILENCE 1
#define PROMPT_MINUTES 2
#define PROMPT_SECONDS 3
#define PROMPT_DURATION 4
#define MELODY_ACK_BEEP 9
#define DISPLAY_INFO_TX_TIMER 0

/* ---- тема: імена елементів ідуть у журнал як є ---- */
#define THEME_ITEM_BG "BG"
#define THEME_ITEM_FG_RSSI_BAR "FG_RSSI_BAR"
#define THEME_ITEM_FG_POLAR_DRAWING "FG_POLAR_DRAWING"
#define THEME_ITEM_FG_SATELLITE_COLOUR "FG_SATELLITE_COLOUR"
#define THEME_ITEM_FG_CHANNEL_NAME "FG_CHANNEL_NAME"
static uint16_t themeFg, themeBg, themeSat, curFg, curBg;   // «рідні» значення (RGB565 з переставленими байтами)
static int themeDaytime = 0;
static uint16_t displayConvertRGB888ToNative(uint32_t c)
{
	return __builtin_bswap16((uint16_t)(((c & 0xf80000) >> 8) + ((c & 0xfc00) >> 5) + ((c & 0xf8) >> 3)));
}
#define PLATFORM_COLOUR_FORMAT_TO_RGB888(x) ((uint32_t)((((x) & 0xf800) << 8) + (((x) & 0x7e0) << 5) + (((x) & 0x1f) << 3)))
static uint32_t rgbOf(uint16_t native) { uint16_t c = __builtin_bswap16(native); return PLATFORM_COLOUR_FORMAT_TO_RGB888(c); }

static void displayThemeResetToDefault(void) { curFg = themeFg; curBg = themeBg; printf("reset\n"); }
static void displayThemeApply(const char *fg, const char *bg)
{
	curFg = (strcmp(fg, "FG_SATELLITE_COLOUR") == 0) ? themeSat : themeFg;
	curBg = themeBg;
	printf("theme %s %s\n", fg, bg);
}
static void displaySetForegroundAndBackgroundColours(uint16_t fg, uint16_t bg) { curFg = fg; curBg = bg; printf("colour %06X %06X\n", rgbOf(fg), rgbOf(bg)); }
static void displayGetForegroundAndBackgroundColours(uint16_t *fg, uint16_t *bg) { *fg = curFg; *bg = curBg; }

static void logText(const char *op, int x, int y, int font, const char *t)
{
	printf("%s %d %d %d ", op, x, y, font);
	for (const unsigned char *p = (const unsigned char *)t; *p; p++) { printf("%02X", *p); }
	printf("\n");
}
static void displayPrintAt(int x, int y, const char *t, ucFont_t f) { logText("text", x, y, f, t); }
static void displayPrintCentered(int y, const char *t, ucFont_t f) { logText("centred", 0, y, f, t); }
static void displayClearBuf(void) { printf("clearbuf\n"); }
static void displayFillRect(int x, int y, int w, int h, bool inv) { printf("fill_rect %d %d %d %d %d\n", x, y, w, h, inv); }
static void displayDrawRect(int x, int y, int w, int h, bool inv) { printf("draw_rect %d %d %d %d %d\n", x, y, w, h, inv); }
static void displayDrawLine(int a, int b, int c, int d, bool inv) { printf("draw_line %d %d %d %d %d\n", a, b, c, d, inv); }
static void displayDrawCircle(int x, int y, int r, bool inv) { printf("draw_circle %d %d %d %d\n", x, y, r, inv); }
static void displayFillCircle(int x, int y, int r, bool inv) { printf("fill_circle %d %d %d %d\n", x, y, r, inv); }
static void displayFillTriangle(int a, int b, int c, int d, int e, int f, bool inv) { printf("fill_triangle %d %d %d %d %d %d %d\n", a, b, c, d, e, f, inv); }
static void displayDrawFastHLine(int x, int y, int w, bool inv) { printf("fast_hline %d %d %d %d\n", x, y, w, inv); }
static void displayDrawFastVLine(int x, int y, int h, bool inv) { printf("fast_vline %d %d %d %d\n", x, y, h, inv); }
static void displayDrawXBitmap(int x, int y, const uint8_t *b, int w, int h, bool inv)
{
	printf("xbitmap %d %d %d %d %d ", x, y, w, h, inv);
	for (int i = 0; i < ((w + 7) / 8) * h; i++) { printf("%02X", b[i]); }
	printf("\n");
}
static void displayRender(void) { printf("render\n"); }
static void displayRenderRows(int a, int b) { printf("rows %d %d\n", a, b); }
static bool notificationVisible = false;
static bool uiNotificationIsVisible(void) { return notificationVisible; }

/* ---- мова, озвучка, звук ---- */
struct lang { const char *list_empty, *satellite, *time, *maximum, *pass, *none, *inHHMMSS, *hours, *azimuth, *elevation, *minutes, *seconds, *voice_prompt_level_1, *APRS; };
static struct lang langStrings = { LANG_LIST_EMPTY, LANG_SATELLITE, "time", LANG_MAXIMUM, LANG_PASS, LANG_NONE, "in", "hours", "azimuth", "elevation", "minutes", "seconds", LANG_VOICE, "APRS" };
static const struct lang *currentLanguage = &langStrings;
static bool voicePlaying = false;
static void voicePromptsInit(void) { printf("vp init\n"); }
static void voicePromptsAppendString(const char *s) { logText("vp_string", 0, 0, 0, s); }
static void voicePromptsAppendLanguageString(const char *s) { (void)s; printf("vp lang\n"); }
static void voicePromptsAppendInteger(int v) { printf("vp int %d\n", v); }
static void voicePromptsAppendPrompt(int p) { printf("vp prompt %d\n", p); }
static void voicePromptsPlay(void) { printf("vp play\n"); }
static bool voicePromptsIsPlaying(void) { return voicePlaying; }
static void soundSetMelody(int m) { printf("melody %d\n", m); }

/* ---- стан екрана ---- */
static struct { time_t_custom dateTimeSecs; struct { int alarmType; time_t_custom alarmTime; uint32_t currentSatellite; } SatelliteAndAlarmData; } uiDataGlobal;
static struct { int timezone; int audioPromptMode; } nonVolatileSettings;
static satelliteData_t satelliteDataNative[NUM_SATELLITES];
static satelliteData_t *currentActiveSatellite = &satelliteDataNative[0];
static int numSatellitesLoaded = 0;
static int currentlyDisplayedListPosition = 0;
static int predictionsListNumSatellitePassesDisplayed, predictionsListSelectedSatellite;
static int displayMode = 0;
static bool hasRecalculated = false;
static bool satelliteVisible = false;
static satelliteResults_t currentSatelliteResults;
static satelliteFreq_t currentSatelliteFreqIndex = SATELLITE_VOICE_FREQ;
static uint32_t menuSatelliteScreenNextUpdateTime;
static const uint32_t ALARM_OFFSET_SECS = 60;
static int previousMenu = 0;
static int menuSystemGetPreviouslyPushedMenuNumber(bool keep) { (void)keep; return previousMenu; }
static uint32_t ticksGetMillis(void) { return 1000; }
static int rssiDbm = -105;
static int trxGetRSSIdBm(int dev) { (void)dev; return rssiDbm; }
#define RADIO_DEVICE_PRIMARY 0
static void uiUtilityRenderHeader(bool a, bool b, bool c) { (void)a; (void)b; (void)c; printf("header\n"); }
static struct tm *gmtime_r_Custom(const time_t_custom *t, struct tm *r) { time_t v = *t; return gmtime_r(&v, r); }
static int trackAz0[NUM_SATELLITES], trackSpan[NUM_SATELLITES];
static int satelliteGetMaximumElevation(const satelliteData_t *sat, int n) { return sat->predictions.passes[n].satelliteMaxElevation; }
// Прикладна траєкторія для стенда (у прошивці точки рахує satellite.c): дуга кола на небесній сфері через AOS,
// максимум і LOS; у часі, як у низької орбіти, біля горизонту повільно, біля максимуму швидко.
static void sampleDir(double az, double el, double *v)
{
	az *= M_PI / 180.0; el *= M_PI / 180.0;
	v[0] = cos(el) * sin(az); v[1] = cos(el) * cos(az); v[2] = sin(el);
}
static void sampleCross(const double *a, const double *b, double *r)
{
	r[0] = a[1] * b[2] - a[2] * b[1]; r[1] = a[2] * b[0] - a[0] * b[2]; r[2] = a[0] * b[1] - a[1] * b[0];
}
static void sampleTrack(int az0, int span, int maxEl, double k, int *az, int *el)
{
	double a[3], m[3], b[3], ba[3], ma[3], n[3], c[3], u[3], v[3], p[3], len, na, angB, angM, th;

	k = (k < 0.0) ? 0.0 : ((k > 1.0) ? 1.0 : k);
	sampleDir(az0, 0, a); sampleDir(az0 + (span / 2.0), maxEl, m); sampleDir(az0 + span, 0, b);
	for (int i = 0; i < 3; i++) { ba[i] = b[i] - a[i]; ma[i] = m[i] - a[i]; }
	sampleCross(ba, ma, n);
	len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (len < 1e-9) { *az = (az0 + 720) % 360; *el = (int)lround(maxEl * sin(M_PI * k)); return; }
	for (int i = 0; i < 3; i++) { n[i] /= len; }
	na = n[0] * a[0] + n[1] * a[1] + n[2] * a[2];
	for (int i = 0; i < 3; i++) { c[i] = n[i] * na; u[i] = a[i] - c[i]; }
	sampleCross(n, u, v);
	angB = atan2((b[0] - c[0]) * v[0] + (b[1] - c[1]) * v[1] + (b[2] - c[2]) * v[2], (b[0] - c[0]) * u[0] + (b[1] - c[1]) * u[1] + (b[2] - c[2]) * u[2]);
	angM = atan2((m[0] - c[0]) * v[0] + (m[1] - c[1]) * v[1] + (m[2] - c[2]) * v[2], (m[0] - c[0]) * u[0] + (m[1] - c[1]) * u[1] + (m[2] - c[2]) * u[2]);
	if (angB < 0) { angB += 2 * M_PI; }
	if (angM < 0) { angM += 2 * M_PI; }
	if (angM > angB) { angB -= 2 * M_PI; }   // іти тим боком кола, де максимум
	th = angB * (0.5 + atan((k - 0.5) * 4.0) / (2.0 * atan(2.0)));
	for (int i = 0; i < 3; i++) { p[i] = c[i] + u[i] * cos(th) + v[i] * sin(th); }
	*az = ((int)lround(atan2(p[0], p[1]) * 180.0 / M_PI) + 360) % 360;
	*el = (int)lround(asin((p[2] > 1.0) ? 1.0 : p[2]) * 180.0 / M_PI);
}
static void satelliteCalculateForDateTimeSecs(const satelliteData_t *sat, time_t_custom t, satelliteResults_t *r, int level)
{
	(void)level;
	int i = (int)(sat - satelliteDataNative);
	const satellitePass_t *p = &sat->predictions.passes[sat->predictions.selectedPassNumber];
	double k = (p->satelliteLOS > p->satelliteAOS) ? ((double)t - p->satelliteAOS) / (p->satelliteLOS - p->satelliteAOS) : 0.0;
	memset(r, 0, sizeof(*r));
	sampleTrack(trackAz0[i], trackSpan[i], p->satelliteMaxElevation, k, &r->azimuthAsInteger, &r->elevationAsInteger);
}
'''

MAIN = r'''
int main(void)
{
	char line[256];

	while (fgets(line, sizeof(line), stdin))
	{
		char cmd[32], arg[64] = { 0 };
		long a = 0, b = 0, c = 0, d = 0, e = 0;

		if (sscanf(line, "%31s", cmd) != 1) { continue; }
		sscanf(line, "%*s %ld %ld %ld %ld %ld", &a, &b, &c, &d, &e);

		if (!strcmp(cmd, "theme")) { themeFg = displayConvertRGB888ToNative(a); themeBg = displayConvertRGB888ToNative(b); themeSat = displayConvertRGB888ToNative(c); curFg = themeFg; curBg = themeBg; }
		else if (!strcmp(cmd, "now")) { uiDataGlobal.dateTimeSecs = a; }
		else if (!strcmp(cmd, "tz")) { nonVolatileSettings.timezone = a; }
		else if (!strcmp(cmd, "voice")) { nonVolatileSettings.audioPromptMode = a; }
		else if (!strcmp(cmd, "playing")) { voicePlaying = a; }
		else if (!strcmp(cmd, "visible")) { satelliteVisible = a; }
		else if (!strcmp(cmd, "notification")) { notificationVisible = a; }
		else if (!strcmp(cmd, "recalculated")) { hasRecalculated = a; }
		else if (!strcmp(cmd, "mode")) { displayMode = a; }
		else if (!strcmp(cmd, "sat")) { sscanf(line, "%*s %*d %63s %ld %ld", arg, &b, &c); snprintf(satelliteDataNative[a].name, 17, "%s", arg); trackAz0[a] = b; trackSpan[a] = c; if (a >= numSatellitesLoaded) { numSatellitesLoaded = a + 1; } }
		else if (!strcmp(cmd, "pass")) { satellitePass_t *p = &satelliteDataNative[a].predictions.passes[b]; p->satelliteAOS = c; p->satelliteLOS = d; p->satellitePassDuration = d - c; p->satelliteMaxElevation = e; p->valid = PREDICTION_RESULT_OK; if ((uint32_t)(b + 1) > satelliteDataNative[a].predictions.numPasses) { satelliteDataNative[a].predictions.numPasses = b + 1; } }
		else if (!strcmp(cmd, "valid")) { satelliteDataNative[a].predictions.passes[b].valid = c; }
		else if (!strcmp(cmd, "numpasses")) { satelliteDataNative[a].predictions.numPasses = b; }
		else if (!strcmp(cmd, "current")) { uiDataGlobal.SatelliteAndAlarmData.currentSatellite = a; currentActiveSatellite = &satelliteDataNative[a]; }
		else if (!strcmp(cmd, "selected")) { currentActiveSatellite->predictions.selectedPassNumber = a; }
		else if (!strcmp(cmd, "alarm")) { uiDataGlobal.SatelliteAndAlarmData.alarmType = a; uiDataGlobal.SatelliteAndAlarmData.alarmTime = b; }
		else if (!strcmp(cmd, "position")) { currentSatelliteResults.azimuthAsInteger = a; currentSatelliteResults.elevationAsInteger = b; }
		else if (!strcmp(cmd, "freq")) { currentSatelliteResults.freqs[a].rxFreq = b; currentSatelliteResults.freqs[a].txFreq = c; }
		else if (!strcmp(cmd, "freqindex")) { currentSatelliteFreqIndex = a; }
		else if (!strcmp(cmd, "lostick")) { satUiLosTick(); }
		else if (!strcmp(cmd, "draw"))
		{
			uiEvent_t ev = { 0, 5000 };
			sscanf(line, "%*s %63s %ld %ld", arg, &a, &b);       // екран, announceVP, за часом
			satUiTimerRedraw = b;
			printf("begin\n");
			if (!strcmp(arg, "list")) { satUiDrawList(a); }
			else if (!strcmp(arg, "radar")) { satUiDrawRadar(&ev, a); }
			else if (!strcmp(arg, "pass")) { satUiDrawPass(a); }
			else if (!strcmp(arg, "aprstx")) { satUiDrawMain(&ev, a); menuSatelliteAprsTxLabel(); }   // R148-FIX4: головний екран, потім пакет
			else { satUiDrawMain(&ev, a); }
			printf("end %u %d\n", menuSatelliteScreenNextUpdateTime, predictionsListSelectedSatellite);
			satUiTimerRedraw = false;
		}
		fflush(stdout);
	}

	return 0;
}
'''

_cache = {}


def c_literal(text):
    """Рядок -> C-літерал у cp1251 (вісімкові коди)."""
    return '"%s"' % "".join(("\\%03o" % b) if (b < 32 or b > 126 or b in (34, 92)) else chr(b) for b in text.encode("cp1251"))


def build(screen_source=None, header_source=None, language="ua"):
    """Зібрати стенд; screen_source/header_source -- підмінений текст (для мутантів). Повертає шлях до програми."""
    key = (screen_source, header_source, language)
    if key in _cache:
        return _cache[key]
    import screen_views as sv
    with open(SCREEN_C, encoding="utf-8") as f:
        src = screen_source if screen_source is not None else f.read()
    a = src.index(BEGIN)
    block = src[a:src.index(END, a) + len(END)]
    tmp = tempfile.mkdtemp(prefix="satui_")
    atexit.register(shutil.rmtree, tmp, True)
    inc = os.path.join(APP, "include")
    if header_source is not None:
        os.makedirs(os.path.join(tmp, "functions"))
        with open(os.path.join(tmp, "functions", "satellite_ui.h"), "w", encoding="utf-8") as f:
            f.write(header_source)
    langs = {"LANG_LIST_EMPTY": sv.UA["list_empty"], "LANG_SATELLITE": sv.UA["satellite"], "LANG_MAXIMUM": sv.UA["maximum"],
             "LANG_PASS": sv.UA["pass"], "LANG_NONE": sv.UA["none"], "LANG_VOICE": sv.UA["voice_prompt_level_1"]}
    defines = "".join("#define %s %s\n" % (k, c_literal(v)) for k, v in langs.items())
    c = os.path.join(tmp, "harness.c")
    with open(c, "w", encoding="utf-8") as f:
        f.write(defines + PRELUDE + "\n" + block + "\n" + MAIN)
    exe = os.path.join(tmp, "harness")
    cmd = ["gcc", "-std=gnu11", "-w", "-DENABLE_SAT_UI", "-DPLATFORM_MDUV380", "-I", tmp, "-I", inc, c, "-o", exe, "-lm"]
    if language == "ua":
        cmd.insert(1, "-DLANGUAGE_BUILD_UKRAINIAN")
    subprocess.run(cmd, check=True)
    _cache[key] = exe
    return exe


def run(commands, exe=None):
    """Виконати команди стенда; -> (усі рядки журналу, [журнал кожного draw])."""
    out = subprocess.run([exe or build()], input="\n".join(commands) + "\n", capture_output=True, text=True, check=True, env=dict(os.environ, TZ="UTC")).stdout.splitlines()
    draws, cur = [], None
    for line in out:
        if line == "begin":
            cur = []
        elif line.startswith("end "):
            cur.append(line)
            draws.append(cur)
            cur = None
        elif cur is not None:
            cur.append(line)
    return out, draws


def text_of(line):
    """Рядок тексту з запису text/centred/vp_string."""
    parts = line.split(" ")
    return bytes.fromhex(parts[4]).decode("cp1251") if len(parts) > 4 else ""


def texts(log):
    return [text_of(x) for x in log if x.startswith(("text ", "centred "))]


def replay(log, d, header=None):
    """Відтворити журнал на screen_sim.Display `d`. header(d) малює шапку каналу."""
    def colour(value):
        return d.fixed_colour(int(value, 16))

    for line in log:
        p = line.split(" ")
        op, a = p[0], p[1:]
        if op == "reset":
            d.theme_reset()
        elif op == "theme":
            d.theme_apply(sim.IT[a[0]], sim.IT[a[1]])
        elif op == "colour":
            d.theme_apply(colour(a[0]), colour(a[1]))
        elif op == "clearbuf":
            d.clear_buf()
        elif op in ("text", "centred"):
            x, y, font = int(a[0]), int(a[1]), int(a[2])
            raw = bytes.fromhex(a[3]) if len(a) > 3 else b""
            (d.print_at(x, y, raw, font) if op == "text" else d.print_centered(y, raw, font))
        elif op in ("fill_rect", "draw_rect", "draw_line", "draw_circle", "fill_circle", "fill_triangle", "fast_hline", "fast_vline"):
            v = [int(x) for x in a]
            getattr(d, op)(*v[:-1], bool(v[-1]))
        elif op == "xbitmap":
            x, y, w, h, inv = [int(x) for x in a[:5]]
            d.draw_xbitmap(x, y, bytes.fromhex(a[5]), w, h, bool(inv))
        elif op == "header" and header is not None:
            header(d)
    return d


# ---------------------------------------------------------------------------------------------------------------------------------
#  Приклади для передпоказу (дані ВИГАДАНІ) і генератор tools/satui_views_data.py
# ---------------------------------------------------------------------------------------------------------------------------------
NOW = 1797336000                     # 2026-12-15 12:00:00 UTC
TZ_UKRAINE_WINTER = 0x80 | (64 + 8)  # UTC+2
# колір-мітка теми у записі: replay у screen_views замінює їх на елементи BG / FG_DEFAULT
MARK = {"dark": {"fg": 0xF0F0F0, "bg": 0x080408}, "light": {"fg": 0x000800, "bg": 0xF8F8F8}}
MARK_SAT = {"dark": 0xF87070, "light": 0x006400}
SAMPLE_SATS = (("SO-50", 215, 150, NOW + 28 * 60 + 20, 825, 62), ("ISS", 300, -170, NOW + 41 * 60, 650, 34), ("AO-91", 20, 140, NOW + 95 * 60, 480, 12),
               ("RS-44", 250, 100, NOW + 3 * 3600 + 300, 1020, 48), ("AO-73", 160, -130, NOW + 5 * 3600, 700, 25), ("PO-101", 10, 120, NOW + 6 * 3600 + 900, 540, 15))
VIEW_KEYS = ("satellite_list", "satellite", "satellite_radar_pass", "satellite_pass", "satellite_main", "satellite_main_pass")


def sample_commands(mode, during=False):
    m = MARK[mode]
    cmds = ["theme %d %d %d" % (m["fg"], m["bg"], MARK_SAT[mode]), "tz %d" % TZ_UKRAINE_WINTER, "voice 0"]
    for i, (name, az0, span, aos, dur, el) in enumerate(SAMPLE_SATS):
        cmds += ["sat %d %s %d %d" % (i, name, az0, span), "pass %d 0 %d %d %d" % (i, aos, aos + dur, el)]
    aos, dur = SAMPLE_SATS[0][3], SAMPLE_SATS[0][4]
    now = (aos + 330) if during else NOW
    cmds += ["current 0", "now %d" % now, "alarm %d %d" % (1, SAMPLE_SATS[1][3] - 60), "position %d %d" % ((243, 49) if during else (215, -20)),
             "freq 0 436795000 145850000", "recalculated 1"]
    if during:
        cmds.append("visible 1")
    return cmds


def sample_log(key, mode):
    """Журнал одного з виглядів VIEW_KEYS на прикладних даних."""
    during = key in ("satellite_radar_pass", "satellite_main_pass")
    screen = {"satellite_list": "list", "satellite": "radar", "satellite_radar_pass": "radar", "satellite_pass": "pass",
              "satellite_main": "main", "satellite_main_pass": "main"}[key]
    _out, draws = run(sample_commands(mode, during) + ["draw %s 0 0" % screen])
    return [x for x in draws[0] if not x.startswith(("end ", "vp ", "vp_string", "render", "rows "))]


def views_data_text():
    out = ['# -*- coding: utf-8 -*-', '"""ЗГЕНЕРОВАНО tools/satui_host.py зі СПРАВЖНЬОГО коду малювання (menuSatelliteScreen.c, R148-SATUI). Руками не правити:',
           'python3 tools/satui_host.py. test_r148satui.py перевіряє, що файл відповідає коду."""', 'MARK = %r' % MARK, 'VIEWS = {']
    for key in VIEW_KEYS:
        out.append("    %r: {" % key)
        for mode in ("dark", "light"):
            out.append("        %r: (" % mode)
            out += ["            %r," % x for x in sample_log(key, mode)]
            out.append("        ),")
        out.append("    },")
    out.append("}")
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    with open(os.path.join(HERE, "satui_views_data.py"), "w", encoding="utf-8") as f:
        f.write(views_data_text())
    print("tools/satui_views_data.py оновлено")
