#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "esp_log.h"

#include "string_utils.h"

#define TAG "utils"

size_t count_char(const char c, const char *string)
{
    size_t count = 0;
    size_t i = 0;

    while (string[i] != '\0')
    {
        if (string[i] == c)
        {
            count++;
        }

        i++;
    }

    return count;
}

int split(const char delim,
          const char *string,
          char **tokens,
          const size_t tokens_size)
{
    size_t l = 0;
    size_t r = 0;

    for (size_t i = 0; i < tokens_size; i++)
    {
        const char *next_delim = strchr(string + l, delim);
        if (next_delim != NULL)
        {
            // If delim is found, r is the idx of the delim
            r = next_delim - string;
        }
        else
        {
            // If delim is found, r is the idx of the nullterm
            r = strlen(string);
            if (string[r] != '\0')
            {
                ESP_LOGE(TAG, "String is not null terminated");
                return -1;
            }
        }

        size_t len = r - l;
        strncpy(tokens[i], string + l, len);
        tokens[i][len] = '\0';

        l = r + 1;
    }

    return 0;
}

bool init_string_array(char** string_array,
                       const size_t string_array_size,
                       const size_t max_string_size)
{
    for(size_t i = 0; i < string_array_size; i++)
    {
        string_array[i] = calloc(max_string_size, sizeof(char));
        if(!string_array[i])
        {
            return false;
        }
    }

    return true;
}

void free_string_array(char** string_array,
                       const size_t string_array_size)
{
    for(size_t i = 0; i < string_array_size; i++)
    {
        free(string_array[i]);
    }
}