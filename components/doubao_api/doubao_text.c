#include "doubao_text.h"

#include <stdint.h>
#include <string.h>

#define TTS_CHUNK_MAX_BYTES 72

static size_t utf8_char_len(unsigned char lead)
{
    if ((lead & 0x80) == 0) {
        return 1;
    }
    if ((lead & 0xE0) == 0xC0) {
        return 2;
    }
    if ((lead & 0xF0) == 0xE0) {
        return 3;
    }
    if ((lead & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

void doubao_text_sanitize_speech(const char *in, char *out, size_t out_size)
{
    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!in) {
        return;
    }

    size_t o = 0;
    for (size_t i = 0; in[i] && o + 1 < out_size;) {
        unsigned char c = (unsigned char)in[i];
        size_t adv = utf8_char_len(c);

        if (adv == 1) {
            if (c == '*' || c == '#' || c == '`' || c == '_') {
                i++;
                continue;
            }
            if (c >= 0x20 || c == '\n') {
                out[o++] = (char)c;
            }
            i++;
            continue;
        }

        /* Skip emoji / supplementary planes (TTS and LCD cannot use them well). */
        if (adv >= 4) {
            i += adv;
            continue;
        }

        if (in[i + adv - 1] == '\0') {
            break;
        }

        for (size_t k = 0; k < adv && o + 1 < out_size; ++k) {
            out[o++] = in[i + k];
        }
        i += adv;
    }
    out[o] = '\0';
}

static bool text_is_strong_break(uint32_t cp)
{
    return cp == '。' || cp == '！' || cp == '？' || cp == '；' || cp == '：' || cp == ';' || cp == ':' ||
           cp == '\n';
}

static bool text_is_weak_break(uint32_t cp)
{
    return cp == '，' || cp == ',' || cp == '、' || cp == '.' || cp == '!' || cp == '?';
}

static uint32_t utf8_decode(const char *s, size_t len)
{
    const unsigned char *p = (const unsigned char *)s;
    if (len == 1) {
        return p[0];
    }
    if (len == 2) {
        return ((uint32_t)(p[0] & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
    }
    if (len == 3) {
        return ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (uint32_t)(p[2] & 0x3F);
    }
    return 0;
}

bool doubao_text_next_tts_chunk(const char *text, size_t *offset, char *chunk, size_t chunk_size)
{
    if (!text || !offset || !chunk || chunk_size < 8) {
        return false;
    }

    size_t start = *offset;
    while (text[start] == ' ' || text[start] == '\n' || text[start] == '\r') {
        ++start;
    }
    if (!text[start]) {
        return false;
    }

    size_t o = 0;
    size_t i = start;
    size_t break_at = 0;

    while (text[i] && o + 4 < chunk_size && o < TTS_CHUNK_MAX_BYTES) {
        unsigned char lead = (unsigned char)text[i];
        size_t adv = utf8_char_len(lead);
        if (adv >= 4 || text[i + adv - 1] == '\0') {
            i += adv;
            continue;
        }

        uint32_t cp = utf8_decode(&text[i], adv);
        memcpy(chunk + o, text + i, adv);
        o += adv;
        i += adv;

        if (text_is_strong_break(cp)) {
            break_at = o;
            break;
        }
        if (text_is_weak_break(cp)) {
            break_at = o;
        }

        if (o >= TTS_CHUNK_MAX_BYTES) {
            if (break_at > 0) {
                o = break_at;
            }
            break;
        }
    }

    if (o == 0) {
        return false;
    }

    chunk[o] = '\0';
    *offset = start + o;
    while (text[*offset] == ' ' || text[*offset] == '\n' || text[*offset] == '\r') {
        ++(*offset);
    }
    return true;
}
