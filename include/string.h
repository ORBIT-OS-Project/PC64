/*
 * Copyright (c) 2025, Ibrahim KAIKAA <ibrahimkaikaa@gmail.com>
 * SPDX-License-Identifier: GPL-3.0
 */

#ifndef PC_STRING_H
#define PC_STRING_H

#include <stddef.h>

int strcmp(const char *s1, const char *s2);
int strncmp(const char *s1, const char *s2, size_t n);
char *strcpy(char *dest, const char *src);
char *strncpy(char *dest, const char *src, size_t n);
char *strcat(char *dest, const char *src);
char *strncat(char *dst, const char *src, size_t ssize);
char *strstr(const char *str, const char *substr);
size_t strlen(const char *s);
size_t vstrlen(const char *s);
int atoi(const char *nptr);
char *itohex(unsigned long value, char *buffer);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
void *memset(void *dest, int value, size_t count);
void *memcpy(void *dest, const void *src, size_t n);
void *memmove(void *dest, const void *src, size_t n);
int memcmp(const void *s1, const void *s2, size_t n);
void *memchr(const void *s, int c, size_t n);

#endif
