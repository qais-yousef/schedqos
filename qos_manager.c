/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#include "sched_attr.h"	/* Must before glib.h include to avoid compilation errors. */

#include <fnmatch.h>
#include <glib.h>
#include <stdbool.h>
#include <stdio.h>

#include "qos_cookie.h"
#include "qos_manager.h"
#include "qos_tagging.h"


/*
 * An instance of an app that has been exec'ed.
 * Same app might have multiple instances being executed.
 */
struct app_instance {
	char *cmdline;
	pid_t tgid;
	void *cookie_registry;
};

/*
 * App config thread_qos tags parsed from json files.
 */
struct thread_qos {
	char *comm;
	char *qos_tag;
	void *cookies;
};

/*
 * App (cmdline) config settings parsed from json files.
 */
struct app_config {
	char *cmdline;
	char *qos_tag;		/* Default QOS tag for all tasks if not explicitly specified */
	uint64_t period;		/* period in ns */
	GHashTable *threads_registry;
	void *local_cookies;
	void *cookies;
};

static GHashTable *app_config_registry;
static GHashTable *app_instance_registry;


static void free_thread_qos(gpointer data)
{
	struct thread_qos *thread = (struct thread_qos *)data;

	destroy_cookie_list(thread->cookies);
	g_free(thread->comm);
	g_free(thread->qos_tag);
	g_free(thread);
}

static void create_thread_registry(struct app_config *app)
{
	app->threads_registry = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_thread_qos);
}

static void destroy_threads_registry(struct app_config *app)
{
	g_hash_table_destroy(app->threads_registry);
}

static void* lookup_thread(struct app_config *app, const char *comm)
{
	GHashTableIter iter;
	gpointer key, value;

	void *thread = g_hash_table_lookup(app->threads_registry, comm);
	if (thread)
		return thread;

	/* Fast path missed: try glob patterns */
	g_hash_table_iter_init(&iter, app->threads_registry);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (fnmatch((const char *)key, comm, 0) == 0)
			return value;
	}
	return NULL;
}

static void free_app_config(gpointer data)
{
	struct app_config *app = (struct app_config *)data;
	destroy_threads_registry(app);
	destroy_cookie_list(app->local_cookies);
	destroy_cookie_list(app->cookies);
	g_free(app->cmdline);
	g_free(app->qos_tag);
	g_free(app);
}

static void create_app_config_registry(void)
{
	app_config_registry = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_app_config);
}

static void destroy_app_config_registry(void)
{
	g_hash_table_destroy(app_config_registry);
}

static void* lookup_app_config(const char *cmdline)
{
	GHashTableIter iter;
	gpointer key, value;

	void *app = g_hash_table_lookup(app_config_registry, cmdline);
	if (app)
		return app;

	/* Fast path missed: try glob patterns */
	g_hash_table_iter_init(&iter, app_config_registry);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const char *pattern = (const char *)key;

		/*
		 * If the pattern has no path component, match against the
		 * basename only -- so "chrome" matches /usr/bin/chrome, etc.
		 * If it contains a path, match the full cmdline for precise
		 * targeting, e.g. "/usr/bin/python3" vs "/opt/conda/bin/python3".
		 */
		gchar *pattern_base = g_path_get_basename(pattern);
		bool no_path = g_strcmp0(pattern_base, pattern) == 0;
		g_free(pattern_base);

		if (no_path) {
			gchar *cmdline_base = g_path_get_basename(cmdline);
			bool match = fnmatch(pattern, cmdline_base, 0) == 0;
			g_free(cmdline_base);
			if (match)
				return value;
		} else {
			if (fnmatch(pattern, cmdline, 0) == 0)
				return value;
		}
	}
	return NULL;
}

static void free_app_instance(gpointer data)
{
	struct app_instance *app = (struct app_instance *)data;

	destroy_instance_cookie_registry(app->cookie_registry);
	g_free(app->cmdline);
	g_free(app);
}

static void create_app_instance_registry(void)
{
	app_instance_registry = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, free_app_instance);
}

static void destroy_app_instance_registry(void)
{
	g_hash_table_destroy(app_instance_registry);
}

static void* lookup_app_instance(pid_t tgid)
{
	return g_hash_table_lookup(app_instance_registry, GINT_TO_POINTER(tgid));
}


void init_qos_manager(void)
{
	create_app_config_registry();
	create_app_instance_registry();
	init_qos_cookie();
}

void deinit_qos_manager(void)
{
	deinit_qos_cookie();
	destroy_app_config_registry();
	destroy_app_instance_registry();
}

bool add_app_period(const void *app, uint64_t period)
{
	struct app_config *_app = (struct app_config *)app;

	_app->period = period;

	LOG_INFO("Set App Period to %lu", period);

	return true;
}

bool add_app_qos_tag(const void *app, char *qos_tag)
{
	struct app_config *_app = (struct app_config *)app;

	g_free(_app->qos_tag);
	_app->qos_tag = g_strdup(qos_tag);

	LOG_INFO("Set App QoS Tag to %s", qos_tag);

	return true;
}

bool add_app_local_cookie(const void *app, const char *qos_type, const char *name)
{
	struct app_config *_app = (struct app_config *)app;

	if (!append_cookie(&_app->local_cookies, qos_type, name, false)) {
		LOG_ERROR("Failed to add local cookie (%s, %s)", qos_type, name);
		return false;
	}

	LOG_INFO("Add App Local Cookie (%s, %s)", qos_type, name);

	return true;
}

bool add_app_cookie(const void *app, const char *qos_type, const char *name, bool is_global)
{
	struct app_config *_app = (struct app_config *)app;

	if (!append_cookie(&_app->cookies, qos_type, name, is_global)) {
		LOG_ERROR("Failed to add app cookie (%s, %s)", qos_type, name);
		return false;
	}

	LOG_INFO("Add App Cookie (%s, %s) [%s]", qos_type, name, is_global ? "global" : "local");

	return true;
}

static struct thread_qos *lookup_or_create_thread_qos(struct app_config *app, const char *comm)
{
	struct thread_qos *thread;

	thread = g_hash_table_lookup(app->threads_registry, comm);
	if (thread)
		return thread;

	thread = g_new0(struct thread_qos, 1);
	if (!thread)
		return NULL;

	thread->comm = g_strdup(comm);
	g_hash_table_insert(app->threads_registry, g_strdup(comm), thread);

	return thread;
}

bool add_thread_qos_tag(const void *app, const char *comm, char *qos_tag)
{
	struct app_config *_app = (struct app_config *)app;
	struct thread_qos *thread;

	thread = lookup_or_create_thread_qos(_app, comm);
	if (!thread)
		return false;

	g_free(thread->qos_tag);
	thread->qos_tag = g_strdup(qos_tag);

	LOG_INFO("Add QoS Tag for %s: %s", comm, qos_tag);

	return true;
}

bool add_thread_cookie(const void *app, const char *comm, const char *qos_type, const char *name, bool is_global)
{
	struct app_config *_app = (struct app_config *)app;
	struct thread_qos *thread;

	thread = lookup_or_create_thread_qos(_app, comm);
	if (!thread)
		return false;

	if (!append_cookie(&thread->cookies, qos_type, name, is_global)) {
		LOG_ERROR("Failed to add thread cookie (%s, %s) for %s", qos_type, name, comm);
		return false;
	}

	LOG_INFO("Add Thread Cookie for %s: (%s, %s) [%s]",
		 comm, qos_type, name, is_global ? "global" : "local");

	return true;
}

/*
 * Create app_config instance for a new app parsed by app_config.json file
 *
 * Returns a handle to the newly created structure. Handle can be used to add
 * more info as the json files is being parsed.
 */
void *create_app_config(const char *cmdline)
{
	struct app_config *app = g_new0(struct app_config, 1);

	if (!app)
		return NULL;

	LOG_INFO("Creating new app config for %s", cmdline);

	app->cmdline = g_strdup(cmdline);
	app->qos_tag = g_strdup("QOS_DEFAULT");

	/* We can add (unique) aliases easily by inserting more names to point to app*/
	g_hash_table_insert(app_config_registry, g_strdup(cmdline), app);

	create_thread_registry(app);

	return app;
}

/*
 * Create app_config instance for a new app parsed by app_config.json file
 *
 * Returns a handle to the newly created structure. Handle can be used to add
 * more info as the json files is being parsed.
 */
void create_app_instance(const pid_t tgid)
{
	struct app_instance *app = g_new0(struct app_instance, 1);
	struct app_config *cfg;

	if (!app)
		return;

	if (lookup_app_instance(tgid)) {
		LOG_WARN("App instance for %d was already created, overriding", tgid);
		destroy_app_instance(tgid);
	}

	app->cmdline = get_cmdline_by_pid(tgid);
	if (!app->cmdline) {
		g_free(app);
		return;
	}
	app->tgid = tgid;

	cfg = lookup_app_config(app->cmdline);
	if (cfg)
		app->cookie_registry = create_instance_cookie_registry(cfg->local_cookies,
								       app->tgid, app->cmdline);

	g_hash_table_insert(app_instance_registry, GINT_TO_POINTER(tgid), app);

	LOG_INFO("New app instance of %d %s", tgid, app->cmdline);
}

void destroy_app_instance(const pid_t tgid)
{
	struct app_instance *app = lookup_app_instance(tgid);

	if (!app)
		return;

	LOG_INFO("Exit app instance of %d %s", tgid, app->cmdline);

	g_hash_table_remove(app_instance_registry, GINT_TO_POINTER(tgid));
}

bool apply_thread_qos(pid_t pid, pid_t tgid, const char *comm)
{
	struct sched_qos_cookie cookies[SCHED_QOS_MAX];
	char *qos_tag = "QOS_DEFAULT";
	struct app_instance *appi;
	struct thread_qos *thread;
	void *cookie_defs = NULL;
	struct app_config *app;
	size_t nr_cookies = 0;
	uint64_t period = 0;
	int ret = false;

	/* Only apply the tagging to fair tasks */
	if (!is_fair_task(pid))
		return false;

	appi = lookup_app_instance(tgid);
	if (!appi) {
		/*
		 * /proc/<tgid>/cmdline might not be ready when PROC_EVENT_EXEC
		 * fires. Retry here; by PROC_EVENT_COMM it is stable.
		 */
		create_app_instance(tgid);
		appi = lookup_app_instance(tgid);
	}
	if (!appi)
		goto out;

	app = lookup_app_config(appi->cmdline);
	if (!app)
		goto out;

	qos_tag = app->qos_tag;
	period = app->period;
	cookie_defs = app->cookies;

	thread = lookup_thread(app, comm);
	if (!thread)
		goto resolve;

	if (thread->qos_tag)
		qos_tag = thread->qos_tag;
	if (thread->cookies)
		cookie_defs = thread->cookies;
	ret = true;

resolve:
	nr_cookies = resolve_cookies(appi->cookie_registry, cookie_defs,
				     appi->tgid, appi->cmdline,
				     cookies, SCHED_QOS_MAX);

out:
	LOG_INFO("Applying QoS Tag %s for %d:%d %s", qos_tag, pid, tgid, comm);

	apply_thread_qos_tag(pid, comm, qos_tag, period, cookies, nr_cookies);

	return ret;
}
