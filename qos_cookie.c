/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#include "sched_attr.h"	/* Must before glib.h include to avoid compilation errors. */

#include <glib.h>

#include "qos_cookie.h"
#include "qos_tagging.h"


struct qos_cookie {
	uint32_t qos_type;
	bool is_global;
	char *name;
};

struct cookie_registry {
	GHashTable *table;
	uint32_t next_cookie_id[SCHED_QOS_MAX];
};

static struct cookie_registry *global_cookie_registry;


static uint32_t alloc_cookie_id(struct cookie_registry *reg, uint32_t qos_type)
{
	if (++reg->next_cookie_id[qos_type] == 0)
		reg->next_cookie_id[qos_type] = 1;

	return reg->next_cookie_id[qos_type];
}

static gchar *gen_cookie_key(uint32_t qos_type, const char *name)
{
	return g_strdup_printf("%u:%s", qos_type, name);
}

static void free_cookie(gpointer data)
{
	struct qos_cookie *cookie = (struct qos_cookie *)data;

	g_free(cookie->name);
	g_free(cookie);
}

static struct cookie_registry *alloc_cookie_registry(void)
{
	struct cookie_registry *reg = g_new0(struct cookie_registry, 1);

	if (!reg)
		return NULL;

	reg->table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	return reg;
}

static void free_cookie_registry(struct cookie_registry *reg)
{
	if (!reg)
		return;

	g_hash_table_destroy(reg->table);
	g_free(reg);
}

static uint32_t insert_cookie_entry(struct cookie_registry *reg, uint32_t qos_type,
				    const char *name, const char *scope_label)
{
	gchar *key = gen_cookie_key(qos_type, name);
	uint32_t cookie_id;

	if (g_hash_table_contains(reg->table, key)) {
		LOG_WARN("Duplicate %s cookie (%u, %s)", scope_label, qos_type, name);
		g_free(key);
		return 0;
	}

	cookie_id = alloc_cookie_id(reg, qos_type);
	g_hash_table_insert(reg->table, key, GUINT_TO_POINTER(cookie_id));
	return cookie_id;
}

void init_qos_cookie(void)
{
	global_cookie_registry = alloc_cookie_registry();
}

void deinit_qos_cookie(void)
{
	free_cookie_registry(global_cookie_registry);
	global_cookie_registry = NULL;
}

bool add_global_cookie(const char *qos_type, const char *name)
{
	uint32_t cookie_id;
	uint32_t type;

	if (!global_cookie_registry || !qos_type || !name)
		return false;

	type = char_to_sched_qos_type(qos_type);
	if (type == SCHED_QOS_NONE || type >= SCHED_QOS_MAX)
		return false;

	cookie_id = insert_cookie_entry(global_cookie_registry, type, name, "global");
	if (!cookie_id)
		return false;

	LOG_INFO("Allocated global cookie %u (%s, %s)", cookie_id, qos_type, name);
	return true;
}

void destroy_cookie_list(void *list)
{
	if (!list)
		return;

	g_list_free_full((GList *)list, free_cookie);
}

bool append_cookie(void **list, const char *qos_type, const char *name, bool is_global)
{
	struct qos_cookie *cookie;
	uint32_t type;

	if (!list || !qos_type || !name)
		return false;

	type = char_to_sched_qos_type(qos_type);
	if (type == SCHED_QOS_NONE || type >= SCHED_QOS_MAX)
		return false;

	cookie = g_new0(struct qos_cookie, 1);
	if (!cookie)
		return false;

	cookie->qos_type = type;
	cookie->is_global = is_global;
	cookie->name = g_strdup(name);
	*list = g_list_append((GList *)*list, cookie);

	return true;
}

void *create_instance_cookie_registry(void *local_cookies, pid_t tgid, const char *cmdline)
{
	struct cookie_registry *reg;
	GList *l;

	if (!local_cookies)
		return NULL;

	reg = alloc_cookie_registry();
	if (!reg)
		return NULL;

	for (l = (GList *)local_cookies; l != NULL; l = l->next) {
		struct qos_cookie *cookie = (struct qos_cookie *)l->data;
		uint32_t cookie_id;

		cookie_id = insert_cookie_entry(reg, cookie->qos_type, cookie->name, "local");
		if (cookie_id)
			LOG_INFO("Allocated local cookie %u for %d (%u, %s)",
				 cookie_id, tgid, cookie->qos_type, cookie->name);
	}

	return reg;
}

void destroy_instance_cookie_registry(void *registry)
{
	free_cookie_registry((struct cookie_registry *)registry);
}

size_t resolve_cookies(void *instance_registry, void *cookies, pid_t tgid, const char *cmdline,
		       struct sched_qos_cookie *sched_qos_cookies, size_t max_cookies)
{
	struct cookie_registry *local_reg = (struct cookie_registry *)instance_registry;
	size_t nr_cookies = 0;
	GList *l;

	if (!cookies)
		return 0;

	for (l = (GList *)cookies; l != NULL && nr_cookies < max_cookies; l = l->next) {
		struct qos_cookie *cookie = (struct qos_cookie *)l->data;
		struct cookie_registry *reg = cookie->is_global ? global_cookie_registry : local_reg;
		uint32_t cookie_id = 0;

		if (reg) {
			gchar *key = gen_cookie_key(cookie->qos_type, cookie->name);

			cookie_id = GPOINTER_TO_UINT(g_hash_table_lookup(reg->table, key));
			g_free(key);
		}
		if (!cookie_id) {
			LOG_ERROR("Undefined %s cookie (%u, %s) for %d %s",
				  cookie->is_global ? "global" : "local",
				  cookie->qos_type, cookie->name, tgid, cmdline);
			continue;
		}
		sched_qos_cookies[nr_cookies].type = cookie->qos_type;
		sched_qos_cookies[nr_cookies].cookie = cookie_id;
		nr_cookies++;
	}

	return nr_cookies;
}
