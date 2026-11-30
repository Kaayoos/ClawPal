#pragma once
/* Plugin packages and their manifests (docs/PLUGINS.md). Kept free of ESP-IDF so the build host
 * tests and fuzzes it (tests/firmware_host/test_plugins.c).
 *
 * A package, little-endian:
 *   "CLAWPLG1"                 8 bytes
 *   manifest length M          4 bytes, 2 to 4096
 *   signature length S         4 bytes, 0 (unverified) or 64 (raw ECDSA P-256 r || s)
 *   ELF length E               4 bytes, 52 to BUDDY_PLUGIN_ELF_MAX
 *   manifest                   M bytes of JSON
 *   signature                  S bytes: the catalog key's signature of SHA-256(manifest)
 *   ELF                        E bytes; the manifest's "sha256" is its SHA-256 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BUDDY_PLUGIN_MAGIC         "CLAWPLG1"
#define BUDDY_PLUGIN_HEADER_SIZE   20u
#define BUDDY_PLUGIN_MANIFEST_MAX  4096u
#define BUDDY_PLUGIN_SIGNATURE     64u
/* A slot is 256 KiB of the storage partition; its first 4 KiB sector says what it holds. */
#define BUDDY_PLUGIN_SLOT_SIZE     0x40000u
#define BUDDY_PLUGIN_SLOT_HEADER   0x1000u
#define BUDDY_PLUGIN_PACKAGE_MAX   (BUDDY_PLUGIN_SLOT_SIZE - BUDDY_PLUGIN_SLOT_HEADER)
#define BUDDY_PLUGIN_ELF_MAX       (BUDDY_PLUGIN_PACKAGE_MAX - BUDDY_PLUGIN_HEADER_SIZE - BUDDY_PLUGIN_MANIFEST_MAX - BUDDY_PLUGIN_SIGNATURE)
#define BUDDY_PLUGIN_ELF_MIN       52u
/* One upload request carries at most this much of the package. */
#define BUDDY_PLUGIN_CHUNK_MAX     32768u

#define BUDDY_PLUGIN_ID_MAX        13u /* the app key is "p_" + id, within settings' 15 */
#define BUDDY_PLUGIN_ICON_LINES    24u
#define BUDDY_PLUGIN_ICON_BOXES    8u
#define BUDDY_PLUGIN_LANGUAGES     2u  /* en, pl */
#define BUDDY_PLUGIN_STRINGS       24u
#define BUDDY_PLUGIN_STRING_MAX    160u
/* Settings the PC app shows for a plugin (the manifest's "settings"). Their values live in the
 * plugin's small storage under each setting's key, as text, and count towards its 8 values. */
#define BUDDY_PLUGIN_SETTINGS      6u
#define BUDDY_PLUGIN_CHOICES       6u
#define BUDDY_PLUGIN_KEY_MAX       15u /* storage keys are 1 to 15 letters, digits or _ */
#define BUDDY_PLUGIN_TEXT_MAX      64u /* the longest text setting */
#define BUDDY_PLUGIN_NO_TEXT       0xffffu
/* What the author says the plugin uses ("permissions") and where it connects ("domains"). The
 * display doesn't enforce them; the PC app shows them before installing and in the details. */
#define BUDDY_PLUGIN_PERMISSIONS   8u
#define BUDDY_PLUGIN_DOMAINS       8u
#define BUDDY_PLUGIN_HOST_MAX      63u

typedef enum {
    BUDDY_PLUGIN_OK = 0,
    BUDDY_PLUGIN_ERR_HEADER,     /* not a package, or its lengths are out of range */
    BUDDY_PLUGIN_ERR_TOO_LARGE,
    BUDDY_PLUGIN_ERR_MANIFEST,   /* the manifest is not valid */
    BUDDY_PLUGIN_ERR_API_MAJOR,  /* built for another API major version */
    BUDDY_PLUGIN_ERR_API_NEWER,  /* built for a newer API minor than this firmware has */
    BUDDY_PLUGIN_ERR_HASH,       /* the ELF is not the one the manifest names */
    BUDDY_PLUGIN_ERR_SIGNATURE,  /* signed, but not by a catalog key this firmware knows */
    BUDDY_PLUGIN_ERR_UPLOAD,     /* a chunk out of order or beyond the declared size */
    BUDDY_PLUGIN_ERR_FULL,       /* no free slot */
    BUDDY_PLUGIN_ERR_LOAD,       /* the ELF did not load (see the log for the symbol) */
    BUDDY_PLUGIN_ERR_STORAGE,    /* flash could not be read or written */
    BUDDY_PLUGIN_ERR_SETTINGS,   /* a setting's value is not one the manifest allows */
} buddy_plugin_error_t;

const char *buddy_plugin_error_name(buddy_plugin_error_t error);

typedef struct {
    uint32_t manifest_length, signature_length, elf_length;
} buddy_plugin_layout_t;

/* Reads the 20-byte header. `total` is the package's full length; it must match exactly. */
buddy_plugin_error_t buddy_plugin_layout(const uint8_t *header, size_t length, uint32_t total, buddy_plugin_layout_t *out);
static inline uint32_t buddy_plugin_manifest_offset(void) { return BUDDY_PLUGIN_HEADER_SIZE; }
static inline uint32_t buddy_plugin_signature_offset(const buddy_plugin_layout_t *l) { return BUDDY_PLUGIN_HEADER_SIZE + l->manifest_length; }
static inline uint32_t buddy_plugin_elf_offset(const buddy_plugin_layout_t *l) { return BUDDY_PLUGIN_HEADER_SIZE + l->manifest_length + l->signature_length; }

typedef enum {
    BUDDY_PLUGIN_SETTING_SWITCH, /* on or off: stored "1" or "0" */
    BUDDY_PLUGIN_SETTING_CHOICE, /* one of 2 to 6 values: stored as the value */
    BUDDY_PLUGIN_SETTING_NUMBER, /* a whole number from min to max: stored in decimal */
    BUDDY_PLUGIN_SETTING_TEXT,   /* up to max_length bytes of display text: stored as is */
} buddy_plugin_setting_type_t;

typedef struct {
    char key[BUDDY_PLUGIN_KEY_MAX + 1];
    uint8_t type, choice_count, max_length;
    int32_t min, max;
    int32_t initial;  /* switch: 0 or 1; choice: the default's index; number: the default */
    uint16_t text;    /* text: the default, in the pool */
    uint16_t label[BUDDY_PLUGIN_LANGUAGES];                          /* pool offsets or NO_TEXT */
    uint16_t choice_value[BUDDY_PLUGIN_CHOICES];
    uint16_t choice_label[BUDDY_PLUGIN_CHOICES][BUDDY_PLUGIN_LANGUAGES];
} buddy_plugin_setting_t;

typedef struct {
    char id[BUDDY_PLUGIN_ID_MAX + 1];
    char key[BUDDY_PLUGIN_ID_MAX + 3];   /* "p_" + id: how settings and the shell name the app */
    char name[25], version[17], author[33];
    uint8_t api_major, api_minor;
    uint8_t sha256[32];
    uint32_t elf_size;
    bool autoload;
    uint8_t icon_lines, icon_boxes;
    uint8_t lines[BUDDY_PLUGIN_ICON_LINES][4]; /* x1 y1 x2 y2 on the 100 x 100 icon grid */
    uint8_t boxes[BUDDY_PLUGIN_ICON_BOXES][5]; /* x y w h radius */
    uint8_t string_count[BUDDY_PLUGIN_LANGUAGES];
    uint16_t string_key[BUDDY_PLUGIN_LANGUAGES][BUDDY_PLUGIN_STRINGS], string_value[BUDDY_PLUGIN_LANGUAGES][BUDDY_PLUGIN_STRINGS];
    uint8_t setting_count;
    buddy_plugin_setting_t settings[BUDDY_PLUGIN_SETTINGS];
    uint8_t permission_count, domain_count;
    uint16_t permission[BUDDY_PLUGIN_PERMISSIONS];                     /* pool offsets */
    uint16_t domain_host[BUDDY_PLUGIN_DOMAINS], domain_why[BUDDY_PLUGIN_DOMAINS];
    uint16_t pool_used;
    char pool[BUDDY_PLUGIN_MANIFEST_MAX];
} buddy_plugin_manifest_t;

/* Parses and checks a manifest of `length` bytes (no terminating NUL needed). `elf_length` is
 * the package's ELF length, which the manifest's "size" must equal. */
buddy_plugin_error_t buddy_plugin_manifest_parse(const char *json, size_t length, uint32_t elf_length, buddy_plugin_manifest_t *out);
/* Whether firmware with API `major`.`minor` can run a plugin built for the manifest's API. */
buddy_plugin_error_t buddy_plugin_api_check(const buddy_plugin_manifest_t *manifest, unsigned major, unsigned minor);
/* The ELF's SHA-256 against the manifest's. */
buddy_plugin_error_t buddy_plugin_hash_check(const buddy_plugin_manifest_t *manifest, const uint8_t sha256[32]);
/* A string for `language` ("en", "pl"), else English, else NULL. */
const char *buddy_plugin_string(const buddy_plugin_manifest_t *manifest, const char *language, const char *key);
/* The app's name and one-line description in `language`. */
const char *buddy_plugin_name(const buddy_plugin_manifest_t *manifest, const char *language);
const char *buddy_plugin_description(const buddy_plugin_manifest_t *manifest, const char *language);
/* A setting's label, or one of its choices' labels, in `language`, else English. */
const char *buddy_plugin_setting_label(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, const char *language);
const char *buddy_plugin_choice_label(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, unsigned choice,
                                      const char *language);
/* The text a setting stores when nobody has changed it. */
void buddy_plugin_setting_default(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, char *out, size_t size);
/* Whether `value` (stored text, `length` bytes) is one the setting allows now; a value kept
 * from an older version of the plugin may not be. */
bool buddy_plugin_setting_valid(const buddy_plugin_manifest_t *manifest, const buddy_plugin_setting_t *setting, const char *value, size_t length);

/* New values for some of a plugin's settings, from the PC: a JSON object of setting keys to
 * values (true/false, a whole number or a string, by type). Each is checked against the manifest
 * and turned into the text the plugin's storage keeps. */
typedef struct {
    uint8_t count;
    uint8_t setting[BUDDY_PLUGIN_SETTINGS];
    char value[BUDDY_PLUGIN_SETTINGS][BUDDY_PLUGIN_TEXT_MAX + 1];
} buddy_plugin_values_t;
buddy_plugin_error_t buddy_plugin_values_parse(const buddy_plugin_manifest_t *manifest, const char *json, size_t length, buddy_plugin_values_t *out);

/* Lower-case hex of the first `bytes` bytes of a hash. */
void buddy_plugin_hex(const uint8_t *hash, unsigned bytes, char *out);

/* An upload in progress: chunks arrive in order, each at most BUDDY_PLUGIN_CHUNK_MAX bytes, and
 * never past the total declared with the first one. */
typedef struct {
    bool active;
    uint32_t total, received;
} buddy_plugin_upload_t;
/* A chunk of `length` bytes at `offset` of a `total`-byte package. Offset 0 starts a new upload
 * (dropping any unfinished one). True when the chunk may be written. */
buddy_plugin_error_t buddy_plugin_upload_chunk(buddy_plugin_upload_t *upload, uint32_t offset, uint32_t length, uint32_t total);
static inline bool buddy_plugin_upload_complete(const buddy_plugin_upload_t *upload)
{
    return upload->active && upload->received == upload->total;
}

/* Signature check (buddy_plugin_sig.c): `signature` (raw r || s) of SHA-256(manifest) by one of
 * `count` uncompressed P-256 public keys (65 bytes each, 0x04 || X || Y). */
bool buddy_plugin_signature_valid(const uint8_t *manifest, size_t manifest_length, const uint8_t signature[64],
                                  const uint8_t (*keys)[65], unsigned count);
