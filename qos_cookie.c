/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#include "sched_attr.h"	/* Must before glib.h include to avoid compilation errors. */

#include <glib.h>

#include "qos_cookie.h"
#include "qos_tagging.h"


struct qos_cookie {
	uint32_t qos_type;
	char *name;
};

struct cookie_registry {
	GHashTable *table;
	uint32_t next_cookie_id[SCHED_QOS_MAX];
};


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

void destroy_cookie_list(void *list)
{
	if (!list)
		return;

	g_list_free_full((GList *)list, free_cookie);
}

bool append_cookie(void **list, const char *qos_type, const char *name)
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

	reg = g_new0(struct cookie_registry, 1);
	if (!reg)
		return NULL;

	reg->table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (l = (GList *)local_cookies; l != NULL; l = l->next) {
		struct qos_cookie *cookie = (struct qos_cookie *)l->data;
		gchar *key = gen_cookie_key(cookie->qos_type, cookie->name);
		uint32_t cookie_id;

		if (g_hash_table_contains(reg->table, key)) {
			LOG_WARN("Duplicate local cookie (%u, %s) for %s",
				 cookie->qos_type, cookie->name, cmdline);
			g_free(key);
			continue;
		}
		cookie_id = alloc_cookie_id(reg, cookie->qos_type);
		g_hash_table_insert(reg->table, key, GUINT_TO_POINTER(cookie_id));
		LOG_INFO("Allocated local cookie %u for %d (%u, %s)",
			 cookie_id, tgid, cookie->qos_type, cookie->name);
	}

	return reg;
}

void destroy_instance_cookie_registry(void *registry)
{
	struct cookie_registry *reg = (struct cookie_registry *)registry;

	if (!reg)
		return;

	g_hash_table_destroy(reg->table);
	g_free(reg);
}

size_t resolve_instance_cookies(void *registry, void *cookies, pid_t tgid, const char *cmdline,
				struct sched_qos_cookie *sched_qos_cookies, size_t max_cookies)
{
	struct cookie_registry *reg = (struct cookie_registry *)registry;
	size_t nr_cookies = 0;
	GList *l;

	if (!reg || !cookies)
		return 0;

	for (l = (GList *)cookies; l != NULL && nr_cookies < max_cookies; l = l->next) {
		struct qos_cookie *cookie = (struct qos_cookie *)l->data;
		gchar *key = gen_cookie_key(cookie->qos_type, cookie->name);
		uint32_t cookie_id = GPOINTER_TO_UINT(g_hash_table_lookup(reg->table, key));

		g_free(key);
		if (!cookie_id) {
			LOG_ERROR("Undefined local cookie (%u, %s) for %d %s",
				  cookie->qos_type, cookie->name, tgid, cmdline);
			continue;
		}
		sched_qos_cookies[nr_cookies].type = cookie->qos_type;
		sched_qos_cookies[nr_cookies].cookie = cookie_id;
		nr_cookies++;
	}

	return nr_cookies;
}
