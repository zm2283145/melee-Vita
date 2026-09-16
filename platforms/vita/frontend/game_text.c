#include "game_text.h"

#include "game_scene_assets.h"
#include "../disc_probe.h"
#include "../vita_log.h"

#include <vita2d.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DISC_DOL_OFFSET 0x420u
#define DISC_FST_HEADER 0x424u
#define FONT_KERNING_ADDRESS UINT32_C(0x8040cb00)
#define FONT_ATLAS_ADDRESS UINT32_C(0x8040cd40)
#define FONT_GLYPHS 287u
#define GLYPH_SIZE 32u
#define FONT_COLUMNS 16u
#define FONT_ROWS ((FONT_GLYPHS + FONT_COLUMNS - 1u) / FONT_COLUMNS)

struct melee_vita_game_text {
    unsigned char* archive;
    const unsigned char* data;
    uint32_t data_size;
    uint32_t table_offset;
    unsigned char kerning[FONT_GLYPHS * 2u];
    vita2d_texture* atlas;
    bool ready;
};

struct text_state {
    float scale_x, scale_y;
    float spacing_x, spacing_y;
    uint32_t color;
    unsigned int alignment;
    bool fitting;
    bool kerning;
};

static uint16_t be16(const unsigned char* p)
{
    return (uint16_t) ((uint16_t) p[0] << 8u | p[1]);
}

static int16_t be_s16(const unsigned char* p)
{
    return (int16_t) be16(p);
}

static uint32_t be32(const unsigned char* p)
{
    return (uint32_t) p[0] << 24u | (uint32_t) p[1] << 16u |
           (uint32_t) p[2] << 8u | p[3];
}

static int read_at(FILE* file, uint32_t offset, void* output, size_t size)
{
    return fseek(file, (long) offset, SEEK_SET) == 0 &&
           fread(output, 1, size, file) == size;
}

static int find_disc_file(FILE* file, const char* wanted,
                          uint32_t* offset_out, uint32_t* size_out)
{
    unsigned char header[12], root[12];
    if (!read_at(file, DISC_FST_HEADER, header, sizeof(header))) return 0;
    const uint32_t fst_offset = be32(header);
    const uint32_t fst_size = be32(header + 4u);
    if (fst_size < sizeof(root) ||
        !read_at(file, fst_offset, root, sizeof(root))) return 0;
    const uint32_t entries = be32(root + 8u);
    const uint32_t strings = fst_offset + entries * 12u;
    for (uint32_t i = 1u; i < entries; ++i) {
        unsigned char entry[12];
        if (!read_at(file, fst_offset + i * 12u, entry, sizeof(entry)))
            return 0;
        const uint32_t type_name = be32(entry);
        if ((type_name >> 24u) != 0u) continue;
        const uint32_t name_offset = type_name & UINT32_C(0x00ffffff);
        if (strings + name_offset >= fst_offset + fst_size) continue;
        char name[96] = { 0 };
        if (fseek(file, (long) (strings + name_offset), SEEK_SET) != 0)
            return 0;
        for (uint32_t n = 0u; n + 1u < sizeof(name); ++n) {
            const int c = fgetc(file);
            if (c <= 0) break;
            name[n] = (char) c;
        }
        if (strcmp(name, wanted) == 0) {
            *offset_out = be32(entry + 4u);
            *size_out = be32(entry + 8u);
            return 1;
        }
    }
    return 0;
}

static int read_dol_virtual(FILE* file, uint32_t address, void* output,
                            uint32_t size)
{
    unsigned char disc_header[4], dol_header[0xe4];
    if (!read_at(file, DISC_DOL_OFFSET, disc_header, sizeof(disc_header)))
        return 0;
    const uint32_t dol_offset = be32(disc_header);
    if (!read_at(file, dol_offset, dol_header, sizeof(dol_header))) return 0;
    for (uint32_t section = 0u; section < 18u; ++section) {
        const uint32_t file_slot = section < 7u
            ? section * 4u : 0x1cu + (section - 7u) * 4u;
        const uint32_t address_slot = section < 7u
            ? 0x48u + section * 4u : 0x64u + (section - 7u) * 4u;
        const uint32_t size_slot = section < 7u
            ? 0x90u + section * 4u : 0xacu + (section - 7u) * 4u;
        const uint32_t section_file = be32(dol_header + file_slot);
        const uint32_t section_address = be32(dol_header + address_slot);
        const uint32_t section_size = be32(dol_header + size_slot);
        if (address >= section_address && size <= section_size &&
            address - section_address <= section_size - size)
            return read_at(file, dol_offset + section_file +
                                     address - section_address,
                           output, size);
    }
    return 0;
}

static unsigned char i4_pixel(const unsigned char* glyph, uint32_t x,
                              uint32_t y)
{
    const uint32_t block = (y / 8u) * 4u + x / 8u;
    const unsigned char pair =
        glyph[block * 32u + (y & 7u) * 4u + (x & 7u) / 2u];
    return (unsigned char) (((x & 1u) == 0u ? pair >> 4u : pair & 0x0fu) *
                            17u);
}

static int create_font_atlas(struct melee_vita_game_text* text,
                             const unsigned char* glyphs)
{
    text->atlas = vita2d_create_empty_texture(
        FONT_COLUMNS * GLYPH_SIZE, FONT_ROWS * GLYPH_SIZE);
    if (text->atlas == NULL) return 0;
    unsigned char* destination = vita2d_texture_get_datap(text->atlas);
    const uint32_t stride = vita2d_texture_get_stride(text->atlas);
    memset(destination, 0, (size_t) stride * FONT_ROWS * GLYPH_SIZE);
    for (uint32_t glyph = 0u; glyph < FONT_GLYPHS; ++glyph) {
        const uint32_t atlas_x = glyph % FONT_COLUMNS * GLYPH_SIZE;
        const uint32_t atlas_y = glyph / FONT_COLUMNS * GLYPH_SIZE;
        const unsigned char* source = glyphs + glyph * 512u;
        for (uint32_t y = 0u; y < GLYPH_SIZE; ++y) {
            uint32_t* row = (uint32_t*) (destination +
                (size_t) (atlas_y + y) * stride) + atlas_x;
            for (uint32_t x = 0u; x < GLYPH_SIZE; ++x) {
                const uint32_t alpha = i4_pixel(source, x, y);
                row[x] = UINT32_C(0x00ffffff) | alpha << 24u;
            }
        }
    }
    vita2d_texture_set_filters(text->atlas, SCE_GXM_TEXTURE_FILTER_LINEAR,
                               SCE_GXM_TEXTURE_FILTER_LINEAR);
    return 1;
}

struct melee_vita_game_text* melee_vita_game_text_load(void)
{
    struct melee_vita_game_text* text = calloc(1, sizeof(*text));
    if (text == NULL) return NULL;
    FILE* file = fopen(MELEE_VITA_DISC_PATH, "rb");
    if (file == NULL) return text;
    uint32_t offset = 0u, size = 0u;
    if (!find_disc_file(file, "SdMsgBox.usd", &offset, &size) ||
        size < 0x20u) goto done;
    text->archive = malloc(size);
    if (text->archive == NULL ||
        !read_at(file, offset, text->archive, size)) goto done;
    text->data_size = be32(text->archive + 4u);
    if (text->data_size > size - 0x20u) goto done;
    text->data = text->archive + 0x20u;
    const uint32_t relocations = be32(text->archive + 8u);
    const uint32_t publics = be32(text->archive + 12u);
    const uint32_t externs = be32(text->archive + 16u);
    const uint32_t public_table = 0x20u + text->data_size + relocations * 4u;
    const uint32_t string_table = public_table + publics * 8u + externs * 8u;
    if (string_table > size) goto done;
    bool found = false;
    for (uint32_t i = 0u; i < publics; ++i) {
        const uint32_t entry = public_table + i * 8u;
        if (entry + 8u > size) goto done;
        const uint32_t object = be32(text->archive + entry);
        const uint32_t name = be32(text->archive + entry + 4u);
        if (object >= text->data_size || string_table + name >= size)
            goto done;
        if (strcmp((const char*) text->archive + string_table + name,
                   "SIS_MessageData") == 0) {
            text->table_offset = object;
            found = true;
        }
    }
    if (!found || !read_dol_virtual(file, FONT_KERNING_ADDRESS,
                                    text->kerning,
                                    sizeof(text->kerning))) goto done;
    unsigned char* glyphs = malloc(FONT_GLYPHS * 512u);
    if (glyphs == NULL) goto done;
    const int glyph_read = read_dol_virtual(
        file, FONT_ATLAS_ADDRESS, glyphs, FONT_GLYPHS * 512u);
    if (glyph_read) text->ready = create_font_atlas(text, glyphs) != 0;
    free(glyphs);

done:
    fclose(file);
    melee_vita_log_info("FRONTEND game text ready=%u data=%u",
                        text->ready ? 1u : 0u, text->data_size);
    return text;
}

void melee_vita_game_text_free(struct melee_vita_game_text* text)
{
    if (text == NULL) return;
    if (text->atlas != NULL) vita2d_free_texture(text->atlas);
    free(text->archive);
    free(text);
}

bool melee_vita_game_text_ready(const struct melee_vita_game_text* text)
{
    return text != NULL && text->ready;
}

static float glyph_advance(const struct melee_vita_game_text* text,
                           const struct text_state* state, uint16_t code)
{
    if (code < 0x2000u || code - 0x2000u >= FONT_GLYPHS)
        return 0.0f;
    if (!state->kerning)
        return state->scale_x * (32.0f + state->spacing_x);
    const uint32_t index = (code - 0x2000u) * 2u;
    return state->scale_x * (34.0f + state->spacing_x -
                             text->kerning[index] -
                             text->kerning[index + 1u]);
}

static void consume_control(const unsigned char** cursor,
                            struct text_state* state,
                            const struct text_state* defaults)
{
    const unsigned char* p = *cursor;
    switch (*p) {
    case 5u: p += 3u; break;
    case 6u: p += 5u; break;
    case 7u: case 8u: case 9u: p += 5u; break;
    case 10u:
        state->spacing_x = (float) be_s16(p + 1u) / 256.0f;
        state->spacing_y = (float) be_s16(p + 3u) / 256.0f;
        p += 5u;
        break;
    case 11u:
        state->spacing_x = defaults->spacing_x;
        state->spacing_y = defaults->spacing_y;
        ++p;
        break;
    case 12u:
        state->color = (state->color & UINT32_C(0xff000000)) |
            (uint32_t) p[1] | (uint32_t) p[2] << 8u |
            (uint32_t) p[3] << 16u;
        p += 4u;
        break;
    case 13u: state->color = defaults->color; ++p; break;
    case 14u:
        state->scale_x = (float) be16(p + 1u) / 256.0f;
        state->scale_y = (float) be16(p + 3u) / 256.0f;
        p += 5u;
        break;
    case 15u:
        state->scale_x = defaults->scale_x;
        state->scale_y = defaults->scale_y;
        ++p;
        break;
    case 16u: state->alignment = 1u; ++p; break;
    case 18u: state->alignment = 0u; ++p; break;
    case 20u: state->alignment = 2u; ++p; break;
    case 17u: case 19u: case 21u:
        state->alignment = defaults->alignment; ++p; break;
    case 22u: state->kerning = true; ++p; break;
    case 23u: state->kerning = false; ++p; break;
    case 24u: state->fitting = true; ++p; break;
    case 25u: state->fitting = false; ++p; break;
    default: ++p; break;
    }
    *cursor = p;
}

static float measure_line(const struct melee_vita_game_text* text,
                          const unsigned char* cursor,
                          struct text_state state,
                          const struct text_state* defaults, float* height)
{
    float width = 0.0f;
    *height = 32.0f * state.scale_y;
    while (cursor < text->data + text->data_size && *cursor != 0u &&
           *cursor != 3u) {
        if (*cursor >= 0x20u) {
            width += glyph_advance(text, &state, be16(cursor));
            const float h = 32.0f * state.scale_y;
            if (h > *height) *height = h;
            cursor += 2u;
        } else if (*cursor == 26u) {
            width += state.scale_x * (16.0f + state.spacing_x);
            ++cursor;
        } else {
            consume_control(&cursor, &state, defaults);
        }
    }
    return width - state.spacing_x;
}

void melee_vita_game_text_draw_message(
    const struct melee_vita_game_text* text,
    const struct melee_vita_game_scene_assets* assets, unsigned int message_id,
    float x, float y, float box_width, float scale_x, float scale_y,
    unsigned int alignment, uint32_t color)
{
    if (!melee_vita_game_text_ready(text) || assets == NULL ||
        text->table_offset + (message_id + 1u) * 4u > text->data_size)
        return;
    const uint32_t message_offset = be32(
        text->data + text->table_offset + message_id * 4u);
    if (message_offset >= text->data_size) return;
    const unsigned char* cursor = text->data + message_offset;
    const struct text_state defaults = {
        scale_x, scale_y, 0.0f, 0.0f, color, alignment, false, false,
    };
    struct text_state state = defaults;
    float current_x = 0.0f, current_y = 0.0f;
    float line_height = 32.0f * scale_y;
    float horizontal_fit = 1.0f;
    bool line_started = false;
    for (uint32_t guard = 0u; guard < 4096u &&
         cursor < text->data + text->data_size; ++guard) {
        const unsigned char opcode = *cursor;
        if (opcode == 0u) break;
        if (opcode == 3u) {
            current_y += line_height + state.scale_y * state.spacing_y;
            current_x = 0.0f;
            horizontal_fit = 1.0f;
            line_started = false;
            ++cursor;
            continue;
        }
        if (opcode == 7u) {
            current_x = (float) be_s16(cursor + 1u);
            current_y = (float) be_s16(cursor + 3u);
            line_started = true;
            cursor += 5u;
            continue;
        }
        if (opcode == 26u || opcode >= 0x20u) {
            if (!line_started) {
                const float width = measure_line(
                    text, cursor, state, &defaults, &line_height);
                horizontal_fit = state.fitting && width > box_width
                    ? box_width / width : 1.0f;
                current_x = state.alignment == 1u
                    ? 0.5f * (box_width - width * horizontal_fit)
                    : state.alignment == 2u
                        ? box_width - width * horizontal_fit : 0.0f;
                line_started = true;
            }
            if (opcode == 26u) {
                current_x += horizontal_fit * state.scale_x *
                             (16.0f + state.spacing_x);
                ++cursor;
                continue;
            }
            const uint16_t code = be16(cursor);
            cursor += 2u;
            if (code < 0x2000u || code - 0x2000u >= FONT_GLYPHS)
                continue;
            const uint32_t index = code - 0x2000u;
            float glyph_x = current_x;
            if (state.kerning)
                glyph_x -= state.scale_x *
                           ((float) text->kerning[index * 2u] - 1.0f);
            const float glyph_width = 32.0f * state.scale_x * horizontal_fit;
            const float glyph_height = 32.0f * state.scale_y;
            float left, top, right, bottom;
            if (melee_vita_game_scene_assets_project_text(
                    assets, x + glyph_x, y + current_y, &left, &top) &&
                melee_vita_game_scene_assets_project_text(
                    assets, x + glyph_x + glyph_width,
                    y + current_y + glyph_height, &right, &bottom)) {
                /* SIS positions the first vertex at the glyph's top-left.
                 * Vita2D's rotate helper instead treats x/y as its center. */
                vita2d_draw_texture_tint_part_scale(
                    text->atlas, left, top,
                    (float) (index % FONT_COLUMNS * GLYPH_SIZE),
                    (float) (index / FONT_COLUMNS * GLYPH_SIZE),
                    (float) GLYPH_SIZE, (float) GLYPH_SIZE,
                    (right - left) / GLYPH_SIZE,
                    (bottom - top) / GLYPH_SIZE, state.color);
            }
            current_x += horizontal_fit * glyph_advance(text, &state, code);
            continue;
        }
        consume_control(&cursor, &state, &defaults);
    }
}
