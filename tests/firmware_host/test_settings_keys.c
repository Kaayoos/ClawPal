/* Settings schema 14: apps by key. Included from test_parsers.c after its settings helpers.
 * Every schema from 2 to 13 must keep each choice exactly, or a flash resets someone's settings. */

static const char *const legacy_app_keys[] = { "pc_monitor", "clock", "music", "timer", "codex", "home", "weather",
    "claude", "shortcuts", "audio", "printer", "pins" };

/* The bits each schema could name, and the apps it gains switched on because they came later. */
static int schema_mask(int schema)
{
    return schema == 2 ? 63 : schema < 6 ? 127 : schema < 8 ? 255 : schema < 9 ? 511 : schema < 11 ? 1023 : schema < 13 ? 2047 : 4095;
}

static int schema_gains(int schema)
{
    return (schema == 2 ? 64 : 0) | (schema < 6 ? 128 : 0) | (schema < 8 ? 256 : 0) | (schema < 9 ? 512 : 0) |
           (schema < 11 ? 1024 : 0) | (schema < 13 ? 2048 : 0);
}

/* A schema 2-13 payload with Home's shortcuts and the offline app by number. */
static bool legacy_settings(int schema, int apps, const int *order, unsigned count, int offline, buddy_settings_t *out)
{
    char numbers[64] = "";
    for (unsigned i = 0; i < count; ++i) snprintf(numbers + strlen(numbers), sizeof(numbers) - strlen(numbers), "%s%d", i ? "," : "", order[i]);
    const char *look = schema >= 12 ? ",\"theme\":\"crab\",\"accent\":\"champagne\",\"show_version\":false,\"hide_frame\":false" :
                       schema >= 9 ? ",\"theme\":\"crab\",\"accent\":\"champagne\",\"show_version\":false" :
                       schema >= 7 ? ",\"theme\":\"crab\",\"accent\":\"champagne\"" : "";
    char screen[256] = "", json[1600];
    if (schema >= 3) snprintf(screen, sizeof(screen), ",\"dim_behavior\":1,\"dim_after_seconds\":60,\"dim_brightness\":40,"
        "\"night_enabled\":true,\"night_start\":1,\"night_end\":10,\"offline_app\":%d", offline);
    snprintf(json, sizeof(json),
        "{\"schema\":%d,\"enabled_apps\":%d,\"home_order\":[%s],\"use_24h\":true,\"weather_enabled\":true,"
        "\"city\":\"Warsaw\",\"latitude\":52.2,\"longitude\":21.0,\"timezone\":\"UTC0\"%s%s%s%s}",
        schema, apps, numbers, schema >= 4 ? ",\"language\":\"pl\"" : "", schema >= 5 ? ",\"weather_fahrenheit\":true" : "", look, screen);
    cJSON *root = cJSON_Parse(json);
    buddy_settings_t value;
    bool valid = root && buddy_settings_parse(root, out ? out : &value);
    cJSON_Delete(root);
    return valid;
}

/* A schema 14 payload; the three app fields are given as JSON. */
static bool key_settings(const char *apps_off, const char *home_order, const char *offline, buddy_settings_t *out)
{
    char json[1600];
    snprintf(json, sizeof(json),
        "{\"schema\":14,\"apps_off\":%s,\"home_order\":%s,\"offline_app\":%s,\"use_24h\":true,\"weather_enabled\":true,"
        "\"city\":\"Warsaw\",\"latitude\":52.2,\"longitude\":21.0,\"timezone\":\"UTC0\",\"language\":\"en\","
        "\"weather_fahrenheit\":false,\"dim_behavior\":1,\"dim_after_seconds\":60,\"dim_brightness\":40,"
        "\"theme\":\"crab\",\"accent\":\"champagne\",\"show_version\":false,\"hide_frame\":false,"
        "\"night_enabled\":true,\"night_start\":1,\"night_end\":10}", apps_off, home_order, offline);
    cJSON *root = cJSON_Parse(json);
    buddy_settings_t value;
    bool valid = root && buddy_settings_parse(root, out ? out : &value);
    cJSON_Delete(root);
    return valid;
}

/* The parsed choices equal what the old bits and numbers said. */
static bool keeps_choices(const buddy_settings_t *s, int enabled, const int *order, unsigned count, int offline)
{
    for (unsigned app = 0; app < 12; ++app)
        if (buddy_settings_app_on(s, legacy_app_keys[app]) != ((enabled & (1 << app)) != 0)) return false;
    if (s->home_count != count) return false;
    for (unsigned i = 0; i < count; ++i) if (strcmp(s->home_order[i], legacy_app_keys[order[i]])) return false;
    return strcmp(s->offline_app, legacy_app_keys[offline]) == 0;
}

/* Saved again (always as schema 14) and read back, nothing changes. */
static bool round_trips(const buddy_settings_t *s)
{
    cJSON *json = buddy_settings_json(s);
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(json, "schema");
    buddy_settings_t again;
    bool same = json && cJSON_IsNumber(schema) && schema->valueint == 14 && !cJSON_GetObjectItemCaseSensitive(json, "enabled_apps") &&
        buddy_settings_parse(json, &again) && !strcmp(again.apps_off, s->apps_off) && again.home_count == s->home_count &&
        !strcmp(again.offline_app, s->offline_app) && !strcmp(again.language, s->language) &&
        again.weather_fahrenheit == s->weather_fahrenheit && again.theme == s->theme;
    for (unsigned i = 0; same && i < s->home_count; ++i) same = !strcmp(again.home_order[i], s->home_order[i]);
    cJSON_Delete(json);
    return same;
}

static void key_settings_checks(void)
{
    buddy_settings_t parsed;
    /* Every old schema, with every app it could name switched off one at a time, and all on. */
    bool all = true, trips = true;
    unsigned cases = 0;
    for (int schema = 2; schema <= 13; ++schema) {
        const int mask = schema_mask(schema), order[] = { 0, 4 }, offline = schema < 3 || schema % 2 ? 1 : schema < 6 ? 6 : 7;
        for (int off = -1; off < 12; ++off) {
            if (off == 5 || (off >= 0 && !(mask & (1 << off)))) continue;
            int apps = off < 0 ? mask : mask & ~(1 << off);
            /* Home's shortcuts must be switched on; keep the default pair unless one is off. */
            const int *home = order; unsigned count = (off == 0 || off == 4) ? 0 : 2;
            ++cases;
            bool ok = legacy_settings(schema, apps, home, count, offline, &parsed) &&
                keeps_choices(&parsed, apps | schema_gains(schema), home, count, schema >= 3 ? offline : 1);
            if (!ok) printf("  schema %d apps %d did not keep its choices\n", schema, apps);
            all = all && ok;
            trips = trips && ok && round_trips(&parsed);
        }
    }
    check(all && cases > 100, "every schema from 2 to 13 keeps each app's switch, Home's shortcuts and the offline app");
    check(trips, "old settings saved again as schema 14 read back unchanged");
    {
        const int order[] = { 11, 10, 9, 8, 7 };
        check(legacy_settings(13, 4095 & ~8, order, 5, 7, &parsed) && keeps_choices(&parsed, 4095 & ~8, order, 5, 7) && round_trips(&parsed),
              "schema 13 with five shortcuts and the Timer off keeps them all");
        check(!strcmp(parsed.apps_off, "timer") && !strcmp(parsed.language, "pl") && parsed.weather_fahrenheit,
              "schema 13 lists only the app switched off and keeps the rest of its choices");
    }
    check(legacy_settings(2, 63, (const int[]){ 0, 4 }, 2, 1, &parsed) && parsed.home_count == 2 && !strcmp(parsed.offline_app, "clock"),
          "schema 2 settings keep their shortcuts and show the Clock while the PC is away");
    check(!legacy_settings(13, 4095, (const int[]){ 0, 0 }, 2, 1, NULL), "old settings cannot repeat a shortcut");
    check(!legacy_settings(13, 4095 & ~8, (const int[]){ 3 }, 1, 1, NULL), "old settings cannot put a switched-off app on Home");

    /* Schema 14 itself. */
    check(key_settings("[]", "[\"pc_monitor\",\"codex\",\"claude\",\"music\",\"clock\"]", "\"clock\"", &parsed) && !parsed.apps_off[0] &&
          parsed.home_count == 5 && !strcmp(parsed.home_order[4], "clock") && round_trips(&parsed), "schema 14 settings parse and round-trip");
    check(key_settings("[\"timer\",\"printer\"]", "[\"pins\"]", "\"weather\"", &parsed) && !buddy_settings_app_on(&parsed, "timer") &&
          !buddy_settings_app_on(&parsed, "printer") && buddy_settings_app_on(&parsed, "pins") && !strcmp(parsed.offline_app, "weather"),
          "schema 14 switches apps off by key");
    check(buddy_settings_app_on(&parsed, "notes") && buddy_settings_app_on(&parsed, "home"),
          "an app the settings have never seen is on, and Home always is");
    check(buddy_settings_app_on(&parsed, "time") && buddy_settings_app_on(&parsed, "printers") && !buddy_settings_app_on(&parsed, "timer"), "keys match whole names only");
    check(key_settings("[\"future_app\"]", "[]", "\"clock\"", &parsed) && !buddy_settings_app_on(&parsed, "future_app") && round_trips(&parsed),
          "keys of apps this display does not have are kept");
    check(key_settings("[]", "[\"future_app\"]", "\"future_app\"", &parsed) && !strcmp(parsed.home_order[0], "future_app"),
          "Home and the offline app may name an app this display does not have yet");
    check(!key_settings("[\"home\"]", "[]", "\"clock\"", NULL), "Home cannot be switched off");
    check(!key_settings("[\"Timer\"]", "[]", "\"clock\"", NULL), "keys are lower case");
    check(!key_settings("[\"pc-monitor\"]", "[]", "\"clock\"", NULL), "keys use letters, digits and underscores only");
    check(!key_settings("[\"a_very_long_app_key\"]", "[]", "\"clock\"", NULL), "keys are at most 15 characters");
    check(!key_settings("[\"\"]", "[]", "\"clock\"", NULL), "an empty key is rejected");
    check(!key_settings("[\"timer\",\"timer\"]", "[]", "\"clock\"", NULL), "an app is switched off once");
    check(!key_settings("[1]", "[]", "\"clock\"", NULL), "apps are named, not numbered");
    check(!key_settings("[]", "[0,4]", "\"clock\"", NULL), "Home's shortcuts are named too");
    check(!key_settings("[]", "[]", "1", NULL), "the offline app is named too");
    check(!key_settings("\"timer\"", "[]", "\"clock\"", NULL), "switched-off apps are a list");
    check(!key_settings("[\"timer\"]", "[\"timer\"]", "\"clock\"", NULL), "a switched-off app cannot sit on Home");
    check(!key_settings("[]", "[\"clock\",\"clock\"]", "\"clock\"", NULL), "a shortcut appears once");
    check(!key_settings("[]", "[\"home\"]", "\"clock\"", NULL), "Home is not its own shortcut");
    check(!key_settings("[]", "[\"a\",\"b\",\"c\",\"d\",\"e\",\"f\"]", "\"clock\"", NULL), "Home has five shortcuts at most");
    {
        char many[512] = "[";
        for (int i = 0; i < 24; ++i) snprintf(many + strlen(many), sizeof(many) - strlen(many), "%s\"app_number_%02d\"", i ? "," : "", i);
        strcat(many, "]");
        check(!key_settings(many, "[]", "\"clock\"", NULL), "more switched-off apps than the display can keep are rejected, not cut");
    }
    {
        /* A schema 14 payload without its app fields is not mistaken for an old one. */
        cJSON *json = cJSON_Parse("{\"schema\":14,\"enabled_apps\":4095,\"home_order\":[0],\"use_24h\":true,\"weather_enabled\":true,"
            "\"city\":\"W\",\"latitude\":1,\"longitude\":2,\"timezone\":\"UTC0\",\"language\":\"en\",\"weather_fahrenheit\":false,"
            "\"dim_behavior\":1,\"dim_after_seconds\":60,\"dim_brightness\":40,\"theme\":\"crab\",\"accent\":\"champagne\",\"show_version\":false,"
            "\"hide_frame\":false,\"night_enabled\":true,\"night_start\":1,\"night_end\":10,\"offline_app\":1}");
        check(json && !buddy_settings_parse(json, &parsed), "schema 14 needs apps_off and named shortcuts");
        cJSON_Delete(json);
    }
}
