// Põe na RAM as rotinas e tabelas usadas a cada amostra de áudio. Na flash, elas
// disputavam o cache com as leituras da ROM do jogo.
#ifndef NA_RAM_H
#define NA_RAM_H
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "pico.h"
#define NA_RAM(nome) __not_in_flash_func(nome)
#define TABELA_NA_RAM __not_in_flash("tabelas_som")
#else
#define NA_RAM(nome) nome
#define TABELA_NA_RAM
#endif
#endif
