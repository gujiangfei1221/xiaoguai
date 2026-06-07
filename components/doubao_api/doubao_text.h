#pragma once

#include <stdbool.h>
#include <stddef.h>

void doubao_text_sanitize_speech(const char *in, char *out, size_t out_size);
bool doubao_text_next_tts_chunk(const char *text, size_t *offset, char *chunk, size_t chunk_size);
