#pragma once
#include <stddef.h>

#include "desk_model.h"

/* Agents that went from working to not working between two snapshots. Writes one notice for
 * all of them ("Vendas terminou", "Vendas e mais 2 terminaram") and returns how many. */
int finished_notice(const desk_model_t *prev, const desk_model_t *next, char *text, size_t n);
/* Agents whose run failed ("Vendas falhou", "Vendas e mais 1 falharam"). */
int failed_notice(const desk_model_t *prev, const desk_model_t *next, char *text, size_t n);
