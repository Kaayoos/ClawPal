/* Host checks for plugin packages (firmware/main/plugins/buddy_plugin_pkg.h): the header, the
 * manifest, the API version rule, hash pinning and upload limits, then a fuzz of the manifest
 * and package parsers. Included by test_parsers.c, which supplies check(). The signature check
 * has its own program (test_plugin_signature.c), which needs the real mbedTLS. */
#include "buddy_plugin_pkg.h"
#include "mbedtls/sha256.h"

static const char plugin_manifest[] =
    "{\"format\":1,\"id\":\"hello\",\"name\":\"Hello\",\"version\":\"1.0.0\",\"author\":\"ClawPal examples\",\"api\":\"1.0\","
    "\"size\":64,\"sha256\":\"%s\",\"autoload\":false,"
    "\"icon\":{\"boxes\":[[16,26,68,48,10]],\"lines\":[[30,40,30,60],[44,40,44,60]]},"
    "\"strings\":{\"en\":{\"name\":\"Hello\",\"description\":\"An example\",\"tap\":\"Tap\"},"
    "\"pl\":{\"description\":\"Przyk\xc5\x82\x61\x64\",\"tap\":\"Dotknij\"},\"de\":{\"tap\":\"Tippen\"}},"
    "\"settings\":[{\"key\":\"speed\",\"type\":\"choice\",\"label\":{\"en\":\"Speed\",\"pl\":\"Szybko\xc5\x9b\xc4\x87\"},"
    "\"choices\":[{\"value\":\"slow\",\"label\":{\"en\":\"Slow\"}},{\"value\":\"fast\",\"label\":{\"en\":\"Fast\",\"pl\":\"Szybko\"}}],\"default\":\"fast\"},"
    "{\"key\":\"sound\",\"type\":\"switch\",\"label\":{\"en\":\"Sound\"},\"default\":true},"
    "{\"key\":\"count\",\"type\":\"number\",\"label\":{\"en\":\"Count\"},\"min\":1,\"max\":10,\"default\":3},"
    "{\"key\":\"greeting\",\"type\":\"text\",\"label\":{\"en\":\"Greeting\"},\"max_length\":12,\"default\":\"Hi\"},"
    "{\"key\":\"future\",\"type\":\"colour\",\"label\":{\"en\":\"Colour\"}}]}";

static uint8_t plugin_elf[64];
static char plugin_json[2048];

static size_t plugin_make_manifest(const char *format_override)
{
    uint8_t sha[32];
    char hex[65];
    mbedtls_sha256(plugin_elf, sizeof(plugin_elf), sha, 0);
    buddy_plugin_hex(sha, 32, hex);
    return (size_t)snprintf(plugin_json, sizeof(plugin_json), format_override ? format_override : plugin_manifest, hex);
}

static size_t plugin_make_package(uint8_t *out, const char *manifest, size_t manifest_length, uint32_t signature, uint32_t elf)
{
    memcpy(out, BUDDY_PLUGIN_MAGIC, 8);
    const uint32_t lengths[3] = {(uint32_t)manifest_length, signature, elf};
    for (int i = 0; i < 3; ++i)
        for (int b = 0; b < 4; ++b) out[8 + i * 4 + b] = (uint8_t)(lengths[i] >> (8 * b));
    memcpy(out + BUDDY_PLUGIN_HEADER_SIZE, manifest, manifest_length);
    memset(out + BUDDY_PLUGIN_HEADER_SIZE + manifest_length, 0xa5, signature);
    memcpy(out + BUDDY_PLUGIN_HEADER_SIZE + manifest_length + signature, plugin_elf, elf <= sizeof(plugin_elf) ? elf : sizeof(plugin_elf));
    return BUDDY_PLUGIN_HEADER_SIZE + manifest_length + signature + elf;
}

static buddy_plugin_error_t plugin_parse_text(const char *json)
{
    static buddy_plugin_manifest_t m;
    return buddy_plugin_manifest_parse(json, strlen(json), 64, &m);
}

static buddy_plugin_error_t plugin_values(const buddy_plugin_manifest_t *m, const char *json, buddy_plugin_values_t *out)
{
    return buddy_plugin_values_parse(m, json, strlen(json), out);
}

/* The manifest's settings and the values the PC sends for them. */
static void plugin_json_checks(void);

static void plugin_setting_checks(void)
{
    static buddy_plugin_manifest_t m;
    size_t n = plugin_make_manifest(NULL);
    check(buddy_plugin_manifest_parse(plugin_json, n, 64, &m) == BUDDY_PLUGIN_OK && m.setting_count == 4,
          "plugins: four settings parse and a kind this firmware does not know is left out");
    const buddy_plugin_setting_t *speed = &m.settings[0], *sound = &m.settings[1], *count = &m.settings[2], *greeting = &m.settings[3];
    check(speed->type == BUDDY_PLUGIN_SETTING_CHOICE && sound->type == BUDDY_PLUGIN_SETTING_SWITCH && count->type == BUDDY_PLUGIN_SETTING_NUMBER &&
          greeting->type == BUDDY_PLUGIN_SETTING_TEXT && !strcmp(greeting->key, "greeting"), "plugins: settings keep their kinds and keys");
    check(!strcmp(buddy_plugin_setting_label(&m, speed, "pl"), "Szybko\xc5\x9b\xc4\x87") && !strcmp(buddy_plugin_setting_label(&m, sound, "pl"), "Sound") &&
          !strcmp(buddy_plugin_choice_label(&m, speed, 0, "pl"), "Slow") && !strcmp(buddy_plugin_choice_label(&m, speed, 1, "pl"), "Szybko") &&
          !strcmp(buddy_plugin_choice_label(&m, speed, 2, "en"), ""), "plugins: setting labels fall back to English");
    char value[BUDDY_PLUGIN_TEXT_MAX + 1];
    bool defaults = true;
    const char *expected[] = {"fast", "1", "3", "Hi"};
    for (unsigned i = 0; i < 4; ++i) { buddy_plugin_setting_default(&m, &m.settings[i], value, sizeof(value)); defaults = defaults && !strcmp(value, expected[i]); }
    check(defaults, "plugins: each setting's default is the text its storage keeps");
    #define VALID(s, v) buddy_plugin_setting_valid(&m, s, v, strlen(v))
    check(VALID(speed, "slow") && !VALID(speed, "medium") && !VALID(speed, "slo") && VALID(sound, "0") && !VALID(sound, "2") && !VALID(sound, "") &&
          VALID(count, "10") && VALID(count, "1") && !VALID(count, "11") && !VALID(count, "0") && !VALID(count, "-") && !VALID(count, "3a") &&
          !VALID(count, "99999999999") && VALID(greeting, "Hello there!") && !VALID(greeting, "Hello there!!") && VALID(greeting, "") &&
          !VALID(greeting, "a\tb"), "plugins: stored values are checked against what each setting allows");
    check(!buddy_plugin_setting_valid(&m, sound, "1\0", 2), "plugins: a stored value cannot hide a NUL");
    #undef VALID
    buddy_plugin_values_t v;
    check(plugin_values(&m, "{\"speed\":\"slow\",\"sound\":false,\"count\":7,\"greeting\":\"Yo\"}", &v) == BUDDY_PLUGIN_OK && v.count == 4 &&
          v.setting[0] == 0 && !strcmp(v.value[0], "slow") && !strcmp(v.value[1], "0") && !strcmp(v.value[2], "7") && !strcmp(v.value[3], "Yo"),
          "plugins: the PC's values turn into stored text");
    check(plugin_values(&m, "{\"count\":10}", &v) == BUDDY_PLUGIN_OK && v.count == 1 && v.setting[0] == 2, "plugins: one setting can change alone");
    static const char *const refused[] = {
        "{}", "[]", "{\"other\":1}", "{\"sound\":\"yes\"}", "{\"sound\":1}", "{\"count\":11}", "{\"count\":2.5}", "{\"count\":\"3\"}",
        "{\"speed\":\"medium\"}", "{\"speed\":true}", "{\"greeting\":\"Hello there!!\"}", "{\"greeting\":\"a\\u0001\"}", "{\"greeting\":7}",
        "{\"count\":3,\"count\":4}", "{\"future\":\"red\"}", "{\"count\":1e999}", "{\"count\":-2147483649}"};
    bool all = true;
    for (unsigned i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) all = all && plugin_values(&m, refused[i], &v) == BUDDY_PLUGIN_ERR_SETTINGS && v.count == 0;
    check(all, "plugins: unknown settings, wrong kinds, values out of range and repeats are refused");
    check(buddy_plugin_values_parse(&m, "{\"count\":3}", 5, &v) == BUDDY_PLUGIN_ERR_SETTINGS, "plugins: values are read only up to their length");
    /* Settings that are not well formed refuse the whole manifest, so the author hears of it. */
    static const struct { const char *from, *to, *name; } edits[] = {
        {"\"key\":\"sound\"", "\"key\":\"speed\"", "plugins: setting keys are unique"},
        {"\"default\":\"fast\"", "\"default\":\"medium\"", "plugins: a choice's default is one of its choices"},
        {"{\"value\":\"slow\",\"label\":{\"en\":\"Slow\"}},", "", "plugins: a choice has at least two choices"},
        {"\"value\":\"fast\"", "\"value\":\"slow\"", "plugins: choice values are unique"},
        {"\"min\":1,\"max\":10", "\"min\":10,\"max\":10", "plugins: a number's min is below its max"},
        {"\"default\":3", "\"default\":30", "plugins: a number's default is in range"},
        {"\"max\":10", "\"max\":2000000000", "plugins: numbers stay within a billion"},
        {"\"default\":\"Hi\"", "\"default\":\"Hello there, you\"", "plugins: a text default fits its max_length"},
        {"\"max_length\":12", "\"max_length\":65", "plugins: text settings hold at most 64 bytes"},
        {"\"label\":{\"en\":\"Sound\"}", "\"label\":{\"pl\":\"D\xc5\xbawi\xc4\x99k\"}", "plugins: a setting has an English label"},
        {"\"key\":\"count\"", "\"key\":\"count_of_things_\"", "plugins: setting keys have at most 15 characters"},
        {"\"key\":\"count\"", "\"key\":\"Count\"", "plugins: setting keys are lower case"},
        {"\"type\":\"switch\",", "", "plugins: a setting names its kind"},
        {"\"default\":true", "\"default\":\"on\"", "plugins: a switch's default is true or false"},
    };
    for (unsigned i = 0; i < sizeof(edits) / sizeof(edits[0]); ++i) {
        char bad[2048];
        const char *at = strstr(plugin_json, edits[i].from);
        if (!at) { check(false, edits[i].name); continue; }
        snprintf(bad, sizeof(bad), "%.*s%s%s", (int)(at - plugin_json), plugin_json, edits[i].to, at + strlen(edits[i].from));
        check(plugin_parse_text(bad) == BUDDY_PLUGIN_ERR_MANIFEST, edits[i].name);
    }
    char many[2048] = "";
    size_t used = 0;
    const char *head = strstr(plugin_json, "\"settings\":[");
    used = (size_t)snprintf(many, sizeof(many), "%.*s\"settings\":[", (int)(head - plugin_json), plugin_json);
    for (int i = 0; i < 7; ++i) used += (size_t)snprintf(many + used, sizeof(many) - used, "%s{\"key\":\"s%d\",\"type\":\"switch\",\"label\":{\"en\":\"S\"}}", i ? "," : "", i);
    snprintf(many + used, sizeof(many) - used, "]}");
    check(plugin_parse_text(many) == BUDDY_PLUGIN_ERR_MANIFEST, "plugins: at most six settings");

    /* What the author declares: permissions and domains, shown by the PC app. */
    static const struct { const char *add, *name; bool ok; } declared[] = {
        {"\"permissions\":[\"network\",\"storage\"],\"domains\":[{\"host\":\"api.wheretheiss.at\",\"why\":\"Where the ISS is\"},{\"host\":\"*.example.com\"}],",
         "plugins: permissions and domains parse", true},
        {"\"permissions\":[\"Network\"],", "plugins: permissions are lower-case words", false},
        {"\"permissions\":[\"network\",\"network\"],", "plugins: permissions are not repeated", false},
        {"\"permissions\":\"network\",", "plugins: permissions are a list", false},
        {"\"domains\":[{\"host\":\"evil.com/path\"}],", "plugins: a domain is a host name only", false},
        {"\"domains\":[{\"why\":\"x\"}],", "plugins: a domain names its host", false},
        {"\"domains\":[{\"host\":\"a.*.com\"}],", "plugins: a wildcard only starts a host", false},
    };
    for (unsigned i = 0; i < sizeof(declared) / sizeof(declared[0]); ++i) {
        char text[2048];
        const char *at = strstr(plugin_json, "\"autoload\":");
        snprintf(text, sizeof(text), "%.*s%s%s", (int)(at - plugin_json), plugin_json, declared[i].add, at);
        bool ok = buddy_plugin_manifest_parse(text, strlen(text), 64, &m) == BUDDY_PLUGIN_OK;
        if (ok && i == 0)
            ok = m.permission_count == 2 && !strcmp(m.pool + m.permission[1], "storage") && m.domain_count == 2 &&
                 !strcmp(m.pool + m.domain_host[0], "api.wheretheiss.at") && !strcmp(m.pool + m.domain_why[0], "Where the ISS is") &&
                 !strcmp(m.pool + m.domain_why[1], "");
        check(ok == declared[i].ok, declared[i].name);
    }
}

static void plugin_checks(void)
{
    for (unsigned i = 0; i < sizeof(plugin_elf); ++i) plugin_elf[i] = (uint8_t)(i * 7 + 1);
    static buddy_plugin_manifest_t m;
    size_t n = plugin_make_manifest(NULL);
    check(buddy_plugin_manifest_parse(plugin_json, n, 64, &m) == BUDDY_PLUGIN_OK, "plugins: the example manifest parses");
    check(!strcmp(m.id, "hello") && !strcmp(m.key, "p_hello") && !strcmp(m.version, "1.0.0") && m.api_major == 1 && m.api_minor == 0 &&
          m.elf_size == 64 && m.icon_boxes == 1 && m.icon_lines == 2 && m.boxes[0][4] == 10 && m.lines[1][3] == 60,
          "plugins: manifest fields, key and icon");
    check(!strcmp(buddy_plugin_string(&m, "pl", "tap"), "Dotknij") && !strcmp(buddy_plugin_string(&m, "en", "tap"), "Tap") &&
          !strcmp(buddy_plugin_string(&m, "pl", "name"), "Hello") && buddy_plugin_string(&m, "pl", "missing") == NULL &&
          !strcmp(buddy_plugin_name(&m, "pl"), "Hello") && !strcmp(buddy_plugin_description(&m, "pl"), "Przyk\xc5\x82\x61\x64"),
          "plugins: strings fall back from Polish to English; unknown languages are skipped");

    /* Hash pinning: the ELF must be the one the manifest names, to the bit. */
    uint8_t sha[32];
    mbedtls_sha256(plugin_elf, sizeof(plugin_elf), sha, 0);
    check(buddy_plugin_hash_check(&m, sha) == BUDDY_PLUGIN_OK, "plugins: the ELF's hash matches its manifest");
    sha[31] ^= 1;
    check(buddy_plugin_hash_check(&m, sha) == BUDDY_PLUGIN_ERR_HASH, "plugins: a changed ELF does not match (trust is pinned to the hash)");

    /* API versions: same major, minor no newer than the firmware's. */
    check(buddy_plugin_api_check(&m, 1, 0) == BUDDY_PLUGIN_OK && buddy_plugin_api_check(&m, 1, 3) == BUDDY_PLUGIN_OK,
          "plugins: a 1.0 plugin runs on API 1.0 and 1.3");
    m.api_minor = 4;
    check(buddy_plugin_api_check(&m, 1, 3) == BUDDY_PLUGIN_ERR_API_NEWER, "plugins: a plugin for a newer minor is refused");
    m.api_major = 2; m.api_minor = 0;
    check(buddy_plugin_api_check(&m, 1, 9) == BUDDY_PLUGIN_ERR_API_MAJOR && buddy_plugin_api_check(&m, 3, 0) == BUDDY_PLUGIN_ERR_API_MAJOR,
          "plugins: another major is refused either way");

    /* The manifest's rules. */
    char bad[2048];
    struct { const char *from, *to, *name; } edits[] = {
        {"\"format\":1", "\"format\":2", "an unknown format"},
        {"\"id\":\"hello\"", "\"id\":\"Hello\"", "an id with capitals"},
        {"\"id\":\"hello\"", "\"id\":\"h\"", "a one-letter id"},
        {"\"id\":\"hello\"", "\"id\":\"abcdefghijklmn\"", "an id longer than 13"},
        {"\"id\":\"hello\"", "\"id\":\"1hello\"", "an id starting with a digit"},
        {"\"api\":\"1.0\"", "\"api\":\"1\"", "an API without a minor"},
        {"\"api\":\"1.0\"", "\"api\":\"01.0\"", "an API with a leading zero"},
        {"\"api\":\"1.0\"", "\"api\":\"1.256\"", "an API part over 255"},
        {"\"api\":\"1.0\"", "\"api\":1.0", "an API as a number"},
        {"\"size\":64", "\"size\":65", "a size that is not the ELF's"},
        {"\"size\":64", "\"size\":\"64\"", "a size as text"},
        {"\"version\":\"1.0.0\"", "\"version\":\"1.0 0\"", "a version with a space"},
        {"\"version\":\"1.0.0\"", "\"version\":\"\"", "an empty version"},
        {"\"name\":\"Hello\",\"version\"", "\"name\":\"\",\"version\"", "an empty name"},
        {"[30,40,30,60]", "[30,40,30,160]", "an icon point off the grid"},
        {"[30,40,30,60]", "[30,40,30]", "an icon line of three numbers"},
        {"[30,40,30,60]", "[30,40,30,6.5]", "a fractional icon point"},
        {"\"tap\":\"Tap\"", "\"tap\":\"\"", "an empty string"},
        {"\"tap\":\"Tap\"", "\"Tap\":\"Tap\"", "a string key with capitals"},
        {"\"tap\":\"Tap\"", "\"tap\":7", "a string that is a number"},
        {"\"tap\":\"Tap\"", "\"tap\":\"Tap\",\"tap\":\"Again\"", "a repeated string key"},
        {"\"tap\":\"Tap\"", "\"tap\":\"T\\u0007p\"", "a control character"},
        {"\"autoload\":false", "\"autoload\":1", "autoload as a number"},
    };
    for (unsigned i = 0; i < sizeof(edits) / sizeof(edits[0]); ++i) {
        const char *at = strstr(plugin_json, edits[i].from);
        if (!at) { check(false, edits[i].name); continue; }
        snprintf(bad, sizeof(bad), "%.*s%s%s", (int)(at - plugin_json), plugin_json, edits[i].to, at + strlen(edits[i].from));
        char name[96];
        snprintf(name, sizeof(name), "plugins: refuses %s", edits[i].name);
        check(plugin_parse_text(bad) == BUDDY_PLUGIN_ERR_MANIFEST, name);
    }
    check(plugin_parse_text("[]") == BUDDY_PLUGIN_ERR_MANIFEST && plugin_parse_text("{}") == BUDDY_PLUGIN_ERR_MANIFEST,
          "plugins: refuses a manifest that is not a complete object");
    /* 25 strings: one over the limit. */
    char many[4096] = "{\"format\":1,\"id\":\"many\",\"name\":\"Many\",\"version\":\"1\",\"api\":\"1.0\",\"size\":64,"
                      "\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\",\"strings\":{\"en\":{";
    for (int i = 0; i < 25; ++i) snprintf(many + strlen(many), sizeof(many) - strlen(many), "%s\"k%d\":\"v\"", i ? "," : "", i);
    strcat(many, "}}}");
    check(plugin_parse_text(many) == BUDDY_PLUGIN_ERR_MANIFEST, "plugins: refuses more than 24 strings per language");

    /* The package header. */
    static uint8_t package[BUDDY_PLUGIN_HEADER_SIZE + BUDDY_PLUGIN_MANIFEST_MAX + 64 + 64];
    size_t total = plugin_make_package(package, plugin_json, n, 0, 64);
    buddy_plugin_layout_t layout;
    check(buddy_plugin_layout(package, total, (uint32_t)total, &layout) == BUDDY_PLUGIN_OK && layout.manifest_length == n &&
          layout.elf_length == 64 && buddy_plugin_elf_offset(&layout) == BUDDY_PLUGIN_HEADER_SIZE + n, "plugins: package header");
    check(buddy_plugin_layout(package, total, (uint32_t)total + 1, &layout) == BUDDY_PLUGIN_ERR_HEADER, "plugins: lengths must add up to the upload");
    check(buddy_plugin_layout(package, 19, (uint32_t)total, &layout) == BUDDY_PLUGIN_ERR_HEADER, "plugins: a short header is refused");
    total = plugin_make_package(package, plugin_json, n, 64, 64);
    check(buddy_plugin_layout(package, total, (uint32_t)total, &layout) == BUDDY_PLUGIN_OK && layout.signature_length == 64,
          "plugins: a signed package's header");
    total = plugin_make_package(package, plugin_json, n, 63, 64);
    check(buddy_plugin_layout(package, total, (uint32_t)total, &layout) == BUDDY_PLUGIN_ERR_HEADER, "plugins: a signature is 0 or 64 bytes");
    uint8_t header[BUDDY_PLUGIN_HEADER_SIZE];
    plugin_make_package(package, plugin_json, n, 0, 64);
    memcpy(header, package, sizeof(header));
    header[16] = 0; header[17] = 0; header[18] = 0x10; header[19] = 0; /* ELF of 1 MiB */
    check(buddy_plugin_layout(header, sizeof(header), BUDDY_PLUGIN_HEADER_SIZE + (uint32_t)n + 0x100000, &layout) == BUDDY_PLUGIN_ERR_TOO_LARGE,
          "plugins: an ELF too large for a slot is refused");
    header[16] = 0xff; header[17] = 0xff; header[18] = 0xff; header[19] = 0xff;
    check(buddy_plugin_layout(header, sizeof(header), 0xffffffffu, &layout) != BUDDY_PLUGIN_OK, "plugins: lengths cannot wrap around");
    header[0] = 'X';
    check(buddy_plugin_layout(header, sizeof(header), (uint32_t)total, &layout) == BUDDY_PLUGIN_ERR_HEADER, "plugins: the magic is checked");
    check(BUDDY_PLUGIN_ELF_MAX + BUDDY_PLUGIN_HEADER_SIZE + BUDDY_PLUGIN_MANIFEST_MAX + BUDDY_PLUGIN_SIGNATURE + BUDDY_PLUGIN_SLOT_HEADER == BUDDY_PLUGIN_SLOT_SIZE,
          "plugins: the largest package fills a slot exactly");

    /* Uploads: in order, bounded, started by a chunk holding the header. */
    buddy_plugin_upload_t up = {0};
    const uint32_t size = 70000;
    check(buddy_plugin_upload_chunk(&up, 0, 32768, size) == BUDDY_PLUGIN_OK && buddy_plugin_upload_chunk(&up, 32768, 32768, size) == BUDDY_PLUGIN_OK &&
          !buddy_plugin_upload_complete(&up) && buddy_plugin_upload_chunk(&up, 65536, size - 65536, size) == BUDDY_PLUGIN_OK &&
          buddy_plugin_upload_complete(&up), "plugins: an upload in three chunks");
    up = (buddy_plugin_upload_t){0};
    check(buddy_plugin_upload_chunk(&up, 0, 1000, size) == BUDDY_PLUGIN_OK && buddy_plugin_upload_chunk(&up, 2000, 1000, size) == BUDDY_PLUGIN_ERR_UPLOAD,
          "plugins: a skipped chunk is refused");
    check(buddy_plugin_upload_chunk(&up, 1000, 1000, size) == BUDDY_PLUGIN_OK && buddy_plugin_upload_chunk(&up, 1000, 1000, size) == BUDDY_PLUGIN_ERR_UPLOAD,
          "plugins: a repeated chunk is refused");
    check(buddy_plugin_upload_chunk(&up, 2000, 1000, size + 1) == BUDDY_PLUGIN_ERR_UPLOAD, "plugins: the total cannot change midway");
    check(buddy_plugin_upload_chunk(&up, 2000, BUDDY_PLUGIN_CHUNK_MAX + 1, size) == BUDDY_PLUGIN_ERR_UPLOAD, "plugins: a chunk over 32 KiB is refused");
    check(buddy_plugin_upload_chunk(&up, 2000, size, size) == BUDDY_PLUGIN_ERR_UPLOAD, "plugins: a chunk past the total is refused");
    check(buddy_plugin_upload_chunk(&up, 0, 100, BUDDY_PLUGIN_PACKAGE_MAX + 1) == BUDDY_PLUGIN_ERR_TOO_LARGE && !up.active,
          "plugins: a package larger than a slot is refused at its first chunk");
    check(buddy_plugin_upload_chunk(&up, 0, 10, 100) == BUDDY_PLUGIN_ERR_UPLOAD, "plugins: the first chunk carries the whole header");
    check(buddy_plugin_upload_chunk(&up, 0, 50, 60) == BUDDY_PLUGIN_ERR_HEADER, "plugins: a package too small to hold an ELF is refused");
    up = (buddy_plugin_upload_t){0};
    check(buddy_plugin_upload_chunk(&up, 100, 100, 1000) == BUDDY_PLUGIN_ERR_UPLOAD, "plugins: an upload starts at offset 0");
    plugin_setting_checks();
    plugin_json_checks();
}

/* cp_json_* (buddy_plugin_json.c): the small JSON reader plugins get in API 1.1. */
bool cp_json_number(const char *json, size_t length, const char *path, double *out);
bool cp_json_text(const char *json, size_t length, const char *path, char *out, size_t size);
bool cp_json_bool(const char *json, size_t length, const char *path, bool *out);
int cp_json_count(const char *json, size_t length, const char *path);

static void plugin_json_checks(void)
{
    static const char doc[] =
        " {\"name\":\"iss\",\"latitude\":-12.5e1,\"visible\":true,\"none\":null,\"iss_position\":{\"latitude\":\"51.6\"},"
        "\"crew\":[{\"name\":\"Zo\\u00eb \\ud83d\\ude80\"},{\"name\":\"Kim\"}],\"esc\":\"a\\\"b\\\\c\\/d\\n\",\"zero\":0,\"neg\":-0.5,\"empty\":{}} ";
    const size_t n = sizeof(doc) - 1;
    double d = 0;
    bool b = false;
    char text[64];
    check(cp_json_number(doc, n, "latitude", &d) && d == -125.0 && cp_json_number(doc, n, "zero", &d) && d == 0 &&
          cp_json_number(doc, n, "neg", &d) && d == -0.5, "json: numbers, with exponents and signs");
    check(cp_json_text(doc, n, "name", text, sizeof(text)) && !strcmp(text, "iss") &&
          cp_json_text(doc, n, "iss_position.latitude", text, sizeof(text)) && !strcmp(text, "51.6"),
          "json: strings, and paths through objects");
    check(cp_json_text(doc, n, "crew.0.name", text, sizeof(text)) && !strcmp(text, "Zo\xc3\xab \xf0\x9f\x9a\x80") &&
          cp_json_text(doc, n, "crew.1.name", text, sizeof(text)) && !strcmp(text, "Kim"),
          "json: array indexes, and \\u escapes with surrogate pairs become UTF-8");
    check(cp_json_text(doc, n, "esc", text, sizeof(text)) && !strcmp(text, "a\"b\\c/d\n"), "json: the other escapes");
    check(cp_json_bool(doc, n, "visible", &b) && b && !cp_json_bool(doc, n, "none", &b) && !cp_json_bool(doc, n, "name", &b),
          "json: true and false, and nothing else, are booleans");
    check(cp_json_count(doc, n, "crew") == 2 && cp_json_count(doc, n, "empty") == 0 && cp_json_count(doc, n, "") == 10 &&
          cp_json_count(doc, n, "name") == -1, "json: counts of arrays and objects");
    check(!cp_json_number(doc, n, "name", &d) && !cp_json_text(doc, n, "latitude", text, sizeof(text)) && text[0] == 0 &&
          !cp_json_text(doc, n, "crew.2.name", text, sizeof(text)) && !cp_json_text(doc, n, "missing", text, sizeof(text)) &&
          !cp_json_text(doc, n, "crew.x", text, sizeof(text)) && !cp_json_text(doc, n, "name.", text, sizeof(text)) &&
          !cp_json_text(doc, n, ".name", text, sizeof(text)), "json: wrong types, missing values and bad paths read as nothing");
    char small[3];
    check(!cp_json_text(doc, n, "name", small, sizeof(small)) && small[0] == 0, "json: text that doesn't fit is refused, not cut");
    static const char *const broken[] = {"{\"a\":1", "{\"a\":01}", "{\"a\":1,}", "[1 2]", "{\"a\":\"\\x\"}", "{\"a\":\"\\u0000\"}",
                                         "{\"a\":\"\\ud83d\"}", "{\"a\":tru}", "{\"a\":1} x", "{a:1}", "", "\"\x01\""};
    bool all = true;
    for (unsigned i = 0; i < sizeof(broken) / sizeof(broken[0]); ++i)
        all = all && !cp_json_number(broken[i], strlen(broken[i]), "a", &d) && cp_json_count(broken[i], strlen(broken[i]), "") == -1;
    check(all, "json: a malformed document has no values");
    char deep[200] = "";
    for (int i = 0; i < 40; ++i) strcat(deep, "[");
    for (int i = 0; i < 40; ++i) strcat(deep, "]");
    check(cp_json_count(deep, strlen(deep), "") == -1, "json: nesting deeper than 32 is refused");
    check(cp_json_number("{\"a\":7}xyz", 7, "a", &d) && d == 7, "json: only `length` bytes are read");
}

/* Mutated replies: the reader must not crash, overrun or hand back unterminated text. */
static size_t plugin_json_fuzz(uint32_t *state, const char (*tokens)[10], size_t token_count)
{
    static const char seed[] = "{\"a\":[1,-2.5e3,{\"b\":\"x\\u00e9\\n\"}],\"c\":true,\"d\":{\"e\":null,\"f\":\"\\ud83d\\ude80\"}}";
    char work[256];
    size_t length = sizeof(seed) - 1;
    memcpy(work, seed, length);
    #define JNEXT() (*state ^= *state << 13, *state ^= *state >> 17, *state ^= *state << 5, *state)
    for (unsigned edits = 1 + JNEXT() % 4; edits--;) {
        size_t at = length ? JNEXT() % length : 0;
        switch (JNEXT() % 4) {
        case 0: work[at] ^= (char)(1u << (JNEXT() % 8)); break;
        case 1: if (length) { memmove(work + at, work + at + 1, length - at - 1); --length; } break;
        case 2: {
            const char *token = tokens[JNEXT() % token_count];
            size_t size = strlen(token);
            if (length + size < sizeof(work)) { memmove(work + at + size, work + at, length - at); memcpy(work + at, token, size); length += size; }
            break;
        }
        default: work[at] = (char)(JNEXT() & 0xff); break;
        }
    }
    #undef JNEXT
    char *input = malloc(length ? length : 1);
    if (!input) exit(2);
    memcpy(input, work, length);
    static const char *const paths[] = {"", "a", "a.0", "a.2.b", "c", "d.e", "d.f", "a.9", "zz"};
    size_t found = 0;
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        double d;
        bool b;
        char text[8];
        memset(text, 0x55, sizeof(text));
        found += cp_json_number(input, length, paths[i], &d);
        found += cp_json_bool(input, length, paths[i], &b);
        if (cp_json_text(input, length, paths[i], text, sizeof(text))) ++found;
        if (!memchr(text, 0, sizeof(text))) { check(false, "json: fuzz left text unterminated"); exit(1); }
        (void)cp_json_count(input, length, paths[i]);
    }
    free(input);
    return found;
}

/* Mutated manifests and package headers: the parsers must neither crash nor accept garbage that
 * breaks their own rules. */
static void plugin_fuzz(unsigned iterations)
{
    uint32_t state = 0x2545f491u;
    #define PNEXT() (state ^= state << 13, state ^= state >> 17, state ^= state << 5, state)
    static const char tokens[][10] = {"{", "}", "[", "]", "\"", "\\", ":", ",", "null", "true", "-1", "1e999", "\\u0000", "\xc3", "\xff", "\"en\"", "255"};
    size_t length0 = plugin_make_manifest(NULL);
    size_t accepted = 0, values_accepted = 0, json_found = 0;
    static buddy_plugin_manifest_t m;
    for (unsigned n = 0; n < iterations; ++n) {
        char work[2304];
        size_t length = length0;
        memcpy(work, plugin_json, length);
        for (unsigned edits = 1 + PNEXT() % 4; edits--;) {
            size_t at = length ? PNEXT() % length : 0;
            switch (PNEXT() % 5) {
            case 0: work[at] ^= (char)(1u << (PNEXT() % 8)); break;
            case 1: if (length) { memmove(work + at, work + at + 1, length - at - 1); --length; } break;
            case 2: length = at; break;
            case 3: {
                const char *token = tokens[PNEXT() % (sizeof(tokens) / sizeof(tokens[0]))];
                size_t size = strlen(token);
                if (length + size < sizeof(work)) { memmove(work + at + size, work + at, length - at); memcpy(work + at, token, size); length += size; }
                break;
            }
            default: work[at] = (char)(PNEXT() & 0xff); break;
            }
        }
        /* The parser gets exactly `length` bytes, with no terminator after them. */
        char *input = malloc(length ? length : 1);
        if (!input) exit(2);
        memcpy(input, work, length);
        if (buddy_plugin_manifest_parse(input, length, 64, &m) == BUDDY_PLUGIN_OK) {
            ++accepted;
            bool sane = strlen(m.id) >= 2 && strlen(m.id) <= BUDDY_PLUGIN_ID_MAX && m.elf_size == 64 && m.icon_lines <= BUDDY_PLUGIN_ICON_LINES &&
                        m.icon_boxes <= BUDDY_PLUGIN_ICON_BOXES && m.pool_used <= sizeof(m.pool) && m.string_count[0] <= BUDDY_PLUGIN_STRINGS &&
                        m.string_count[1] <= BUDDY_PLUGIN_STRINGS;
            for (unsigned l = 0; sane && l < 2; ++l)
                for (unsigned i = 0; sane && i < m.string_count[l]; ++i)
                    sane = m.string_key[l][i] < m.pool_used && m.string_value[l][i] < m.pool_used &&
                           strlen(m.pool + m.string_value[l][i]) <= BUDDY_PLUGIN_STRING_MAX;
            sane = sane && m.setting_count <= BUDDY_PLUGIN_SETTINGS;
            for (unsigned i = 0; sane && i < m.setting_count; ++i) {
                const buddy_plugin_setting_t *s = &m.settings[i];
                char value[BUDDY_PLUGIN_TEXT_MAX + 1];
                sane = s->type <= BUDDY_PLUGIN_SETTING_TEXT && strlen(s->key) >= 1 && strlen(s->key) <= BUDDY_PLUGIN_KEY_MAX &&
                       s->label[0] < m.pool_used && (s->type != BUDDY_PLUGIN_SETTING_CHOICE || (s->choice_count >= 2 && s->choice_count <= BUDDY_PLUGIN_CHOICES &&
                       s->initial >= 0 && s->initial < s->choice_count)) && (s->type != BUDDY_PLUGIN_SETTING_TEXT || s->max_length <= BUDDY_PLUGIN_TEXT_MAX);
                if (!sane) break;
                buddy_plugin_setting_default(&m, s, value, sizeof(value));
                /* Every default is a value its own setting allows. */
                sane = buddy_plugin_setting_valid(&m, s, value, strlen(value));
            }
            if (!sane) { check(false, "plugins: fuzz accepted a manifest that breaks its own limits"); free(input); return; }
            (void)buddy_plugin_name(&m, "pl");
        }
        free(input);
        /* Mutated values for the example's settings: refused, or text each setting allows. */
        {
            static buddy_plugin_manifest_t base;
            static bool ready;
            if (!ready) { size_t l = plugin_make_manifest(NULL); ready = buddy_plugin_manifest_parse(plugin_json, l, 64, &base) == BUDDY_PLUGIN_OK; }
            static const char seed[] = "{\"speed\":\"slow\",\"sound\":false,\"count\":7,\"greeting\":\"Yo\"}";
            char values[160];
            size_t vl = sizeof(seed) - 1;
            memcpy(values, seed, vl);
            for (unsigned edits = 1 + PNEXT() % 3; edits--;) {
                size_t at = vl ? PNEXT() % vl : 0;
                switch (PNEXT() % 4) {
                case 0: values[at] ^= (char)(1u << (PNEXT() % 8)); break;
                case 1: if (vl) { memmove(values + at, values + at + 1, vl - at - 1); --vl; } break;
                case 2: {
                    const char *token = tokens[PNEXT() % (sizeof(tokens) / sizeof(tokens[0]))];
                    size_t size = strlen(token);
                    if (vl + size < sizeof(values)) { memmove(values + at + size, values + at, vl - at); memcpy(values + at, token, size); vl += size; }
                    break;
                }
                default: values[at] = (char)(PNEXT() & 0xff); break;
                }
            }
            buddy_plugin_values_t parsed;
            if (ready && buddy_plugin_values_parse(&base, values, vl, &parsed) == BUDDY_PLUGIN_OK) {
                ++values_accepted;
                for (unsigned i = 0; i < parsed.count; ++i)
                    if (parsed.setting[i] >= base.setting_count ||
                        !buddy_plugin_setting_valid(&base, &base.settings[parsed.setting[i]], parsed.value[i], strlen(parsed.value[i]))) {
                        check(false, "plugins: fuzz accepted a setting value its setting does not allow");
                        return;
                    }
            }
        }
        json_found += plugin_json_fuzz(&state, tokens, sizeof(tokens) / sizeof(tokens[0]));
        /* A random header must be refused or describe lengths that add up and fit a slot. */
        uint8_t header[BUDDY_PLUGIN_HEADER_SIZE];
        memcpy(header, BUDDY_PLUGIN_MAGIC, 8);
        for (int i = 8; i < (int)sizeof(header); ++i) header[i] = (uint8_t)PNEXT();
        if (PNEXT() & 1) { header[9] = header[10] = header[11] = 0; header[13] = header[14] = header[15] = 0; header[18] &= 3; header[19] = 0; }
        uint32_t total = PNEXT() % (2 * BUDDY_PLUGIN_SLOT_SIZE);
        buddy_plugin_layout_t layout;
        if (buddy_plugin_layout(header, sizeof(header), total, &layout) == BUDDY_PLUGIN_OK &&
            (total > BUDDY_PLUGIN_PACKAGE_MAX || BUDDY_PLUGIN_HEADER_SIZE + layout.manifest_length + layout.signature_length + layout.elf_length != total)) {
            check(false, "plugins: fuzz accepted a header that does not fit");
            return;
        }
    }
    char name[96];
    snprintf(name, sizeof(name), "plugins: %u mutated manifests and headers survived (%zu manifests accepted)", iterations, accepted);
    check(true, name);
    printf("plugin fuzz: %u inputs, %zu manifests, %zu setting values and %zu JSON values accepted\n", iterations, accepted, values_accepted,
           json_found);
}
