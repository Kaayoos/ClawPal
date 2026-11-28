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
    "\"pl\":{\"description\":\"Przyk\xc5\x82\x61\x64\",\"tap\":\"Dotknij\"},\"de\":{\"tap\":\"Tippen\"}}}";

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
}

/* Mutated manifests and package headers: the parsers must neither crash nor accept garbage that
 * breaks their own rules. */
static void plugin_fuzz(unsigned iterations)
{
    uint32_t state = 0x2545f491u;
    #define PNEXT() (state ^= state << 13, state ^= state >> 17, state ^= state << 5, state)
    static const char tokens[][10] = {"{", "}", "[", "]", "\"", "\\", ":", ",", "null", "true", "-1", "1e999", "\\u0000", "\xc3", "\xff", "\"en\"", "255"};
    size_t length0 = plugin_make_manifest(NULL);
    size_t accepted = 0;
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
            if (!sane) { check(false, "plugins: fuzz accepted a manifest that breaks its own limits"); free(input); return; }
            (void)buddy_plugin_name(&m, "pl");
        }
        free(input);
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
    printf("plugin fuzz: %u inputs, %zu manifests accepted\n", iterations, accepted);
}
