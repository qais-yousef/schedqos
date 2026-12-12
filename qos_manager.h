/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

enum qos_tag;

void init_qos_manager(void);
void deinit_qos_manager(void);
bool add_app_qos_tag(const void *app, char *qos_tag);
bool add_app_period(const void *app, uint64_t period);
bool add_app_local_cookie(const void *app, const char *qos_type, const char *name);
bool add_app_cookie(const void *app, const char *qos_type, const char *name, bool is_global);
bool add_thread_qos_tag(const void *app, const char *comm, char *qos_tag);
bool add_thread_cookie(const void *app, const char *comm, const char *qos_type, const char *name, bool is_global);
void *create_app_config(const char *cmdline);
void create_app_instance(const pid_t tgid);
void destroy_app_instance(const pid_t tgid);
bool apply_thread_qos(pid_t pid, pid_t tgid, const char *comm);
