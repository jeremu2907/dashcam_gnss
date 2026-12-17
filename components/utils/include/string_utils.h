#pragma once

size_t count_char(const char c, const char *string);

int split(const char delim,
          const char *string,
          char **tokens,
          const size_t tokens_size);

bool init_string_array(char** string_array,
                       const size_t string_array_size,
                       const size_t max_string_size);

void free_string_array(char** string_array,
                       const size_t string_array_size);