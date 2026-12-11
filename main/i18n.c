#include "i18n.h"

#include <stdio.h>
#include <string.h>

static lang_t s_lang = LANG_EN;

// Rows: the order of str_id_t. Columns: ES, EN, DE.
//
// The German avoids most umlauts without forcing the language ("Gesamt"
// instead of "Uebersicht"), but the remaining ones are natural and use the
// fallback font.
static const char *const TBL[STR_COUNT][LANG_COUNT] = {
    [STR_PAGE_GASES]     = {"Gases", "Gases", "Gase"},
    [STR_PAGE_CLIMATE]   = {"Clima", "Climate", "Klima"},
    [STR_ALL_OK]         = {"todo en orden", "all clear", "alles in Ordnung"},
    [STR_DRIVEN_BY]      = {"manda el %s", "driven by %s", "bestimmt durch %s"},
    [STR_WAITING]        = {"esperando datos", "waiting for data", "warte auf Daten"},
    [STR_GAS_HINT]       = {"100 = ambiente habitual", "100 = typical air",
                            "100 = normale Umgebung"},
    [STR_NO_SENSOR]      = {"sin sensor - revisa el I2C", "no sensor - check I2C",
                            "kein Sensor - I2C prüfen"},
    [STR_WARMING]        = {"sensor calentando", "sensor warming up",
                            "Sensor heizt auf"},
    [STR_NOT_RESPONDING] = {"sensor no responde", "sensor not responding",
                            "Sensor antwortet nicht"},
    [STR_SETUP_AT]       = {"configura en %s", "set up at %s", "einrichten unter %s"},
    [STR_NO_WIFI]        = {"sin wifi", "no wifi", "kein WLAN"},
    [STR_LBL_TEMP]       = {"Temp", "Temp", "Temp"},
    [STR_LBL_HUM]        = {"Humedad", "Humidity", "Feuchte"},
    [STR_ALARM_TAP]      = {"ALARMA - toca para silenciar", "ALARM - tap to silence",
                            "ALARM - tippen zum Stoppen"},
    [STR_ALARM_HIGH]     = {"%s alto", "%s high", "%s hoch"},
    [STR_ALARM_JUMP]     = {"Subida de VOC", "VOC jump", "VOC-Anstieg"},
    [STR_TAP_SILENCE]    = {"toca para silenciar", "tap to silence", "tippen zum Stoppen"},
    [STR_NO_MQTT]        = {"sin mqtt", "no mqtt", "kein MQTT"},
    [STR_P_BRIGHTNESS]   = {"Brillo", "Brightness", "Helligkeit"},
    [STR_P_UNITS_ON]     = {"Unidades: si", "Units: on", "Einheiten: an"},
    [STR_P_UNITS_OFF]    = {"Unidades: no", "Units: off", "Einheiten: aus"},
    [STR_P_SNOOZE]       = {"Pausar 1 h", "Snooze 1 h", "Pause 1 h"},
    [STR_P_SNOOZED]      = {"Pausado %u min", "Snoozed %u min", "Pause %u min"},
    [STR_P_ABOUT]        = {"Acerca de", "About", "Info"},
    [STR_P_RESTART]      = {"Reiniciar", "Restart", "Neustart"},
    [STR_P_RESTART_SURE] = {"Toca otra vez", "Tap again", "Nochmal tippen"},
    [STR_P_BACK]         = {"Volver", "Back", "Zurück"},
    [STR_P_CLOSE_HINT]   = {"desliza arriba para cerrar", "swipe up to close", "nach oben wischen"},
    [STR_P_WIFI]         = {"WiFi", "WiFi", "WLAN"},
    [STR_P_NOT_CONNECTED]= {"sin conexion", "not connected", "nicht verbunden"},
    [STR_P_CONNECTED]    = {"conectado", "connected", "verbunden"},
    [STR_P_NOT_SET]      = {"sin configurar", "not set", "nicht eingerichtet"},
    [STR_P_SENSOR]       = {"Sensor", "Sensor", "Sensor"},
    [STR_P_OK]           = {"OK", "OK", "OK"},
    [STR_P_BATTERY]      = {"Bateria", "Battery", "Akku"},
    [STR_P_CHARGING]     = {"cargando", "charging", "lädt"},
    [STR_P_PLUGGED]      = {"enchufado", "plugged in", "am Netz"},
    [STR_P_NO_BATTERY]   = {"no (USB)", "none (USB)", "keiner (USB)"},
    [STR_P_BASED_ON]     = {"Basado en Monitor-SEN66 de socquique", "Based on Monitor-SEN66 by socquique", "Basiert auf Monitor-SEN66 von socquique"},
    [STR_P_LICENCE]      = {"Licencia", "Licence", "Lizenz"},
    [STR_P_CLOCK_BRIGHT] = {"Brillo del reloj", "Clock brightness", "Uhr-Helligkeit"},
    [STR_P_TEXT_NORMAL]  = {"Texto: normal", "Text: normal", "Text: normal"},
    [STR_P_TEXT_LARGE]   = {"Texto: grande", "Text: large", "Text: groß"},
    [STR_P_TEXT_RESTART] = {"Toca: reinicia", "Tap: restarts", "Tippen: Neustart"},
    // fork.10 (panel buttons are ~84 px wide: keep them short)
    [STR_P_UPTIME]       = {"Encendido", "Up", "Laufzeit"},
    [STR_P_FAN_CLEANED]  = {"Vent. limpio", "Fan cleaned", "Lüfter gereinigt"},
    [STR_P_NEVER]        = {"nunca", "never", "nie"},
    [STR_P_CLEAN_FAN]    = {"Limpiar", "Clean fan", "Reinigen"},
    [STR_P_CLEANING]     = {"Limpiando", "Cleaning", "Reinigt"},
    [STR_P_SLEEP]        = {"Dormir", "Sleep", "Schlafen"},
    [STR_P_PLUG]         = {"Enchufe", "Fan plug", "Steckdose"},
    [STR_P_PLUG_CHECKING]= {"comprobando...", "checking...", "prüfe..."},
    [STR_P_PLUG_ON]      = {"encendido", "on", "an"},
    [STR_P_PLUG_OFF]     = {"apagado", "off", "aus"},
    [STR_P_PLUG_NO_ANSWER] = {"sin respuesta", "no answer", "keine Antwort"},
    [STR_P_PLUG_TURN_ON] = {"Encender", "Turn plug on", "Einschalten"},
    [STR_P_PLUG_TURN_OFF]= {"Apagar", "Turn plug off", "Ausschalten"},
    [STR_P_PLUG_RETRY]   = {"Reintentar", "Check again", "Erneut prüfen"},
    // fork.10.1: English only from here on (owner)
    [STR_SLEEP_HINT]     = {"Tap to wake", "Tap to wake", "Tap to wake"},
};

// The five levels. In German "MÄSSIG" has an umlaut and is the correct word:
// we do not swap it for a worse one just to avoid the glyph.
static const char *const NIVELES[AIR_LVL_COUNT][LANG_COUNT] = {
    {"BUENO",     "GOOD",      "GUT"},
    {"ACEPTABLE", "FAIR",      "MÄSSIG"},
    {"REGULAR",   "MODERATE",  "MITTEL"},
    {"MALO",      "POOR",      "SCHLECHT"},
    {"MUY MALO",  "VERY POOR", "SEHR SCHLECHT"},
};

static const char *const METRICAS[AIR_METRIC_COUNT][LANG_COUNT] = {
    [AIR_PM1]  = {"PM1.0", "PM1.0", "PM1.0"},
    [AIR_PM25] = {"PM2.5", "PM2.5", "PM2.5"},
    [AIR_PM4]  = {"PM4.0", "PM4.0", "PM4.0"},
    [AIR_PM10] = {"PM10",  "PM10",  "PM10"},
    [AIR_HUM]  = {"Humedad", "Humidity", "Feuchte"},
    [AIR_TEMP] = {"Temperatura", "Temperature", "Temperatur"},
    [AIR_VOC]  = {"VOC", "VOC", "VOC"},
    [AIR_NOX]  = {"NOx", "NOx", "NOx"},
    [AIR_CO2]  = {"CO2", "CO2", "CO2"},
    [AIR_NOISE] = {"Ruido", "Noise", "Lärm"},
};

void i18n_set_lang(lang_t lang)
{
    if (lang >= 0 && lang < LANG_COUNT) s_lang = lang;
}

lang_t i18n_get_lang(void) { return s_lang; }

const char *i18n_lang_code(lang_t lang)
{
    switch (lang) {
    case LANG_EN: return "en";
    case LANG_DE: return "de";
    default:      return "es";
    }
}

lang_t i18n_lang_from_code(const char *code)
{
    if (!code) return LANG_ES;
    if (strncmp(code, "en", 2) == 0) return LANG_EN;
    if (strncmp(code, "de", 2) == 0) return LANG_DE;
    return LANG_ES;
}

const char *T(str_id_t id)
{
    if (id < 0 || id >= STR_COUNT) return "?";
    return TBL[id][s_lang];
}

const char *i18n_level(air_level_t lvl)
{
    if (lvl < 0 || lvl >= AIR_LVL_COUNT) return "---";
    return NIVELES[lvl][s_lang];
}

const char *i18n_metric(air_metric_t m)
{
    if (m < 0 || m >= AIR_METRIC_COUNT) return "?";
    return METRICAS[m][s_lang];
}

// fork.9: day and month names for clock mode. Spanish without accents
// (Miercoles, Sabado) because the fonts have none; German keeps its umlaut
// (März), which the fallback font provides.
static const char *const DIAS[7][LANG_COUNT] = {
    {"Domingo", "Sunday", "Sonntag"},     {"Lunes", "Monday", "Montag"},
    {"Martes", "Tuesday", "Dienstag"},    {"Miercoles", "Wednesday", "Mittwoch"},
    {"Jueves", "Thursday", "Donnerstag"}, {"Viernes", "Friday", "Freitag"},
    {"Sabado", "Saturday", "Samstag"},
};
static const char *const MESES[12][LANG_COUNT] = {
    {"enero", "January", "Januar"},     {"febrero", "February", "Februar"},
    {"marzo", "March", "März"},         {"abril", "April", "April"},
    {"mayo", "May", "Mai"},             {"junio", "June", "Juni"},
    {"julio", "July", "Juli"},          {"agosto", "August", "August"},
    {"septiembre", "September", "September"}, {"octubre", "October", "Oktober"},
    {"noviembre", "November", "November"},    {"diciembre", "December", "Dezember"},
};

void i18n_format_date(char *buf, unsigned len, int wday, int mday, int mon, int year)
{
    if (!buf || !len) return;
    buf[0] = '\0';
    if (wday < 0 || wday > 6 || mon < 0 || mon > 11 || mday < 1 || mday > 31) return;
    const char *d = DIAS[wday][s_lang], *m = MESES[mon][s_lang];
    switch (s_lang) {
    case LANG_ES: snprintf(buf, len, "%s %d de %s de %d", d, mday, m, year); break;
    case LANG_DE: snprintf(buf, len, "%s, %d. %s %d", d, mday, m, year); break;
    default:      snprintf(buf, len, "%s %d %s %d", d, mday, m, year); break;
    }
}
