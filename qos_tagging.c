/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#include "sched_attr.h"	/* Must before glib.h include to avoid compilation errors. */

#include <glib.h>
#include <string.h>

#include "qos_tagging.h"


static struct sched_attr sa_qos_default = {
	.size = sizeof(struct sched_attr),
	.sched_policy = SCHED_BATCH,
	.sched_flags = SCHED_FLAG_RESET_ON_FORK | SCHED_FLAG_UTIL_CLAMP_MIN | SCHED_FLAG_UTIL_CLAMP_MAX,
	.sched_util_max = 1024
};

struct sched_qos_attr {
	bool enabled;
	uint32_t type;
	int64_t value;
	uint32_t cookie;
};

/*
 * A QoS Class or tag that is defined by the user in qos_mappings.json
 */
struct qos_class {
	char *qos_tag;
	struct sched_attr sa;
	struct sched_qos_attr qos[SCHED_QOS_MAX];
};

static GHashTable *qos_class_registry;

/*
 * Create app_config instance for a new app parsed by app_config.json file
 *
 * Returns a handle to the newly created structure. Handle can be used to add
 * more info as the json files is being parsed.
 */
void *create_qos_class(const char *qos_tag)
{
	struct qos_class *class = g_new0(struct qos_class, 1);

	if (!class)
		return NULL;

	LOG_INFO("Creating new QoS Class for %s", qos_tag);

	class->qos_tag = g_strdup(qos_tag);
	class->sa = sa_qos_default;

	g_hash_table_insert(qos_class_registry, g_strdup(qos_tag), class);

	return class;
}

static void free_qos_class(gpointer data)
{
	struct qos_class *class = (struct qos_class *)data;
	g_free(class->qos_tag);
}

static void create_qos_class_registry(void)
{
	qos_class_registry = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_qos_class);
}

static void destroy_qos_class_registry(void)
{
	g_hash_table_destroy(qos_class_registry);
}

static void *lookup_qos_class(const char *qos_tag)
{
	return g_hash_table_lookup(qos_class_registry, qos_tag);
}

static struct qos_class *lookup_or_create_qos_class(const char *qos_tag)
{
	struct qos_class *class = lookup_qos_class(qos_tag);

	if (!class) {
		class = create_qos_class(qos_tag);
		if (!class)
			LOG_ERROR("Failed to create QoS Class %s", qos_tag);
	}

	return class;
}


static uint32_t char_to_policy(char *policy)
{
	if (!policy)
		return SCHED_OTHER;

	if (strcmp(policy, "SCHED_NORMAL") == 0)
		return SCHED_OTHER;
	if (strcmp(policy, "SCHED_OTHER") == 0)
		return SCHED_OTHER;
	else if (strcmp(policy, "SCHED_BATCH") == 0)
		return SCHED_BATCH;
	else if (strcmp(policy, "SCHED_IDLE") == 0)
		return SCHED_IDLE;
	else if (strcmp(policy, "SCHED_FIFO") == 0)
		return SCHED_FIFO;
	else if (strcmp(policy, "SCHED_RR") == 0)
		return SCHED_RR;
	else if (strcmp(policy, "SCHED_DEADLINE") == 0)
		return SCHED_DEADLINE;
	else
		return SCHED_OTHER;
}

static uint32_t char_to_sched_qos_type(char *sched_qos_type)
{
	if (!sched_qos_type)
		return SCHED_QOS_NONE;

	if (strcmp(sched_qos_type, "SCHED_QOS_RAMPUP_MULTIPLIER") == 0)
		return SCHED_QOS_RAMPUP_MULTIPLIER;

	LOG_ERROR("Unknown sched_qos_type %s", sched_qos_type);
	return SCHED_QOS_NONE;
}

static void log_sched_attr(const struct sched_attr *sa)
{
	LOG_VERBOSE("\t.sched_policy: %u", sa->sched_policy);
	LOG_VERBOSE("\t.sched_flags: %lu", sa->sched_flags);
	LOG_VERBOSE("\t.sched_nice: %d", sa->sched_nice);
	LOG_VERBOSE("\t.sched_priority: %u", sa->sched_priority);
	LOG_VERBOSE("\t.sched_runtime: %lu", sa->sched_runtime);
	LOG_VERBOSE("\t.sched_deadline: %lu", sa->sched_deadline);
	LOG_VERBOSE("\t.sched_period: %lu", sa->sched_period);
	LOG_VERBOSE("\t.sched_util_min: %u", sa->sched_util_min);
	LOG_VERBOSE("\t.sched_util_max: %u", sa->sched_util_max);
}

static void log_qos_tag_attr(char *qos_tag)
{
	struct qos_class *class;
	uint32_t type;

	if (!sqos_opts.verbose)
		return;

	class = lookup_qos_class(qos_tag);
	if (!class) {
		LOG_ERROR("Unknown QoS Class %s", qos_tag);
		return;
	}

	LOG_VERBOSE("QoS Tag %s sched_attr:", qos_tag);
	log_sched_attr(&class->sa);
	for (type = SCHED_QOS_NONE + 1; type < SCHED_QOS_MAX; type++) {
		if (!class->qos[type].enabled)
			continue;

		LOG_VERBOSE("\t.sched_qos_type: %u", class->qos[type].type);
		LOG_VERBOSE("\t.sched_qos_value: %ld", class->qos[type].value);
		LOG_VERBOSE("\t.sched_qos_cookie: %u", class->qos[type].cookie);
	}
}

static void log_thread_attr(pid_t pid)
{
	struct sched_attr sa = {};
	uint32_t type;

	if (!sqos_opts.verbose)
		return;

	if (sched_getattr(pid, &sa, sizeof(struct sched_attr), 0) < 0)
		return;

	LOG_VERBOSE("%d sched_attr:", pid);
	log_sched_attr(&sa);

	for (type = SCHED_QOS_NONE + 1; type < SCHED_QOS_MAX; type++) {
		memset(&sa, 0, sizeof(sa));
		sa.sched_qos_type = type;
		if (sched_getattr(pid, &sa, sizeof(struct sched_attr), 0) < 0)
			continue;

		LOG_VERBOSE("\t.sched_qos_type: %u", sa.sched_qos_type);
		LOG_VERBOSE("\t.sched_qos_value: %ld", sa.sched_qos_value);
		LOG_VERBOSE("\t.sched_qos_cookie: %u", sa.sched_qos_cookie);
	}
}

void create_qos_class_alias(const char *qos_tag, const char *target_tag)
{
	struct qos_class *target;
	struct qos_class *alias;

	target = lookup_qos_class(target_tag);
	if (!target) {
		LOG_ERROR("Cannot alias %s: target QoS Class %s doesn't exist",
			  qos_tag, target_tag);
		return;
	}

	alias = lookup_or_create_qos_class(qos_tag);
	if (!alias)
		return;

	alias->sa = target->sa;
	memcpy(alias->qos, target->qos, sizeof(alias->qos));

	LOG_INFO("Aliased QoS Class %s -> %s", qos_tag, target_tag);
}

void parse_thread_qos_mapping_str(char *qos_tag, char *attr, char *value)
{
	struct qos_class *class = lookup_or_create_qos_class(qos_tag);
	struct sched_attr *sa;

	if (!class)
		return;

	sa = &class->sa;

	if (strcmp(attr, "sched_policy") == 0)
		sa->sched_policy = char_to_policy(value);
	else
		LOG_ERROR("Unknown str sched_attr: %s", attr);
}

void parse_thread_qos_mapping_int(char *qos_tag, char *attr, int value)
{
	struct qos_class *class = lookup_or_create_qos_class(qos_tag);
	struct sched_attr *sa;

	if (!class)
		return;

	sa = &class->sa;

	if (strcmp(attr, "sched_nice") == 0)
		sa->sched_nice = value;
	else if (strcmp(attr, "sched_priority") == 0)
		sa->sched_priority = value;
	else if (strcmp(attr, "sched_runtime") == 0)
		sa->sched_runtime = value;
	else if (strcmp(attr, "sched_deadline") == 0)
		sa->sched_deadline = value;
	else if (strcmp(attr, "sched_period") == 0)
		sa->sched_period = value;
	else if (strcmp(attr, "sched_util_min") == 0)
		sa->sched_util_min = value;
	else if (strcmp(attr, "sched_util_max") == 0)
		sa->sched_util_max = value;
	else
		LOG_ERROR("Unknown int sched_attr: %s", attr);
}

void parse_thread_qos_mapping_sched_qos(char *qos_tag, char *qos_type, int64_t value, uint32_t cookie)
{
	struct qos_class *class = lookup_or_create_qos_class(qos_tag);
	uint32_t type;

	if (!class)
		return;

	type = char_to_sched_qos_type(qos_type);
	if (type == SCHED_QOS_NONE || type >= SCHED_QOS_MAX)
		return;

	class->qos[type].enabled = true;
	class->qos[type].type = type;
	class->qos[type].value = value;
	class->qos[type].cookie = cookie;
}

static int do_sched_setattr(pid_t pid, struct sched_attr *sa)
{
	int ret;

retry:
	ret = sched_setattr(pid, sa, 0);
	if (ret && errno == E2BIG) {
		switch (sa->size) {
		case SCHED_ATTR_SIZE_VER1:
			LOG_VERBOSE("Kernel doesn't support SCHED_ATTR_SIZE_VER2, reverting to VER1");
			sa->sched_flags &= ~SCHED_FLAG_QOS;
			goto retry;
		case SCHED_ATTR_SIZE_VER0:
			LOG_VERBOSE("Kernel doesn't support SCHED_ATTR_SIZE_VER1, reverting to VER0");
			sa->sched_flags &= ~SCHED_FLAG_UTIL_CLAMP_MIN;
			sa->sched_flags &= ~SCHED_FLAG_UTIL_CLAMP_MAX;
			sa->sched_flags &= ~SCHED_FLAG_QOS;
			goto retry;
		default:
			LOG_ERROR("Unknown sched_attr version");
			break;
		}
	}
	if (ret)
		LOG_ERROR("Failed to change sched_attr for %d: %d", pid, errno);

	return ret;
}

void apply_thread_qos_tag(pid_t pid, const char *comm, char *qos_tag, uint64_t period)
{
	bool applied_base = false;
	struct qos_class *class;
	struct sched_attr sa;
	uint32_t type;

	class = lookup_qos_class(qos_tag);
	if (!class) {
		LOG_ERROR("QoS Class %s doesn't exist", qos_tag);
		return;
	}

	log_qos_tag_attr(qos_tag);
	log_thread_attr(pid);

	LOG_INFO("Applying QoS Tag %s for %d %s", qos_tag, pid, comm);

	for (type = SCHED_QOS_NONE + 1; type < SCHED_QOS_MAX; type++) {
		if (!class->qos[type].enabled)
			continue;

		if (!applied_base) {
			sa = class->sa;
			sa.sched_flags |= SCHED_FLAG_QOS;
			applied_base = true;
		} else {
			memset(&sa, 0, sizeof(sa));
			sa.size = sizeof(struct sched_attr);
			sa.sched_flags = SCHED_FLAG_KEEP_POLICY | SCHED_FLAG_KEEP_PARAMS | SCHED_FLAG_QOS;
		}

		sa.sched_qos_type = class->qos[type].type;
		sa.sched_qos_value = class->qos[type].value;
		sa.sched_qos_cookie = class->qos[type].cookie;

		if (do_sched_setattr(pid, &sa) || !(sa.sched_flags & SCHED_FLAG_QOS))
			break;
	}

	if (!applied_base) {
		sa = class->sa;
		do_sched_setattr(pid, &sa);
	}

	log_thread_attr(pid);
}

void init_qos_tagging(void)
{
	create_qos_class_registry();
}

void deinit_qos_tagging(void)
{
	destroy_qos_class_registry();
}
