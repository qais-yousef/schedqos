/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "qos_cookie.h"
#include "qos_manager.h"
#include "qos_tagging.h"
#include "sched_profiles.h"

#define APP_CONFIGS_PATH	"app_configs"
#define GLOBAL_COOKIES_PATH	"global_cookies"
#define QOS_MAPPINGS_FILE	"qos_mappings.json"
#define SCHED_PROFILES_FILE	"sched_profiles.json"


static bool __parse_cookie_tuple(const cJSON *cookie, const char **qos, const char **name)
{
	if (!cJSON_IsObject(cookie))
		return false;

	cJSON *qos_node = cJSON_GetObjectItemCaseSensitive(cookie, "qos");
	cJSON *name_node = cJSON_GetObjectItemCaseSensitive(cookie, "name");
	if (!cJSON_IsString(qos_node) || !cJSON_IsString(name_node)) {
		LOG_ERROR("Cookie entry must have string 'qos' and 'name'");
		return false;
	}

	*qos = qos_node->valuestring;
	*name = name_node->valuestring;
	return true;
}

static void __parse_cookie_entry(const void *app, const char *comm, const cJSON *cookie, bool is_def)
{
	bool is_global = false;
	const char *name;
	const char *qos;

	if (!__parse_cookie_tuple(cookie, &qos, &name))
		return;

	if (!is_def) {
		cJSON *scope = cJSON_GetObjectItemCaseSensitive(cookie, "scope");
		if (scope) {
			if (!cJSON_IsString(scope)) {
				LOG_ERROR("Cookie 'scope' must be 'local' or 'global'");
				return;
			}
			if (strcmp(scope->valuestring, "global") == 0) {
				is_global = true;
			} else if (strcmp(scope->valuestring, "local") != 0) {
				LOG_ERROR("Unknown cookie scope '%s'", scope->valuestring);
				return;
			}
		}
	}

	if (is_def)
		add_app_local_cookie(app, qos, name);
	else if (comm)
		add_thread_cookie(app, comm, qos, name, is_global);
	else
		add_app_cookie(app, qos, name, is_global);
}

static void __parse_cookie_node(const void *app, const char *comm, const cJSON *node, bool is_def)
{
	if (cJSON_IsArray(node)) {
		cJSON *item = NULL;
		cJSON_ArrayForEach(item, node)
			__parse_cookie_entry(app, comm, item, is_def);
	} else if (cJSON_IsObject(node)) {
		__parse_cookie_entry(app, comm, node, is_def);
	}
}

static void __parse_cookies(const void *app, const char *comm, const cJSON *node, bool is_def)
{
	if (is_def) {
		cJSON *local_cookies = cJSON_GetObjectItemCaseSensitive(node, "local_cookies");
		if (local_cookies)
			__parse_cookie_node(app, comm, local_cookies, true);
		return;
	}

	cJSON *cookie = cJSON_GetObjectItemCaseSensitive(node, "cookie");
	if (cookie)
		__parse_cookie_node(app, comm, cookie, false);

	cJSON *cookies = cJSON_GetObjectItemCaseSensitive(node, "cookies");
	if (cookies)
		__parse_cookie_node(app, comm, cookies, false);
}

static void __parse_thread_qos_obj(const void *app, const char *comm, const cJSON *obj)
{
	cJSON *qos = cJSON_GetObjectItemCaseSensitive(obj, "qos");
	if (cJSON_IsString(qos)) {
		LOG_INFO("	- %s: %s", comm, qos->valuestring);
		add_thread_qos_tag(app, comm, qos->valuestring);
	}

	__parse_cookies(app, comm, obj, false);
}

static void __parse_thread_qos(const void *app, const cJSON *thread_qos)
{
	cJSON *thread = NULL;

	LOG_INFO("  Thread QoS Settings:");
	cJSON_ArrayForEach(thread, thread_qos) {
		if (cJSON_IsArray(thread)) {
			cJSON *qos = NULL;

			cJSON_ArrayForEach(qos, thread) {
				if (cJSON_IsString(qos)) {
					LOG_INFO("	- %s: %s", thread->string, qos->valuestring);
					add_thread_qos_tag(app, thread->string, qos->valuestring);
				} else if (cJSON_IsObject(qos)) {
					__parse_thread_qos_obj(app, thread->string, qos);
				}
			}
		} else if (cJSON_IsString(thread)) {
			LOG_INFO("	- %s: %s", thread->string, thread->valuestring);
			add_thread_qos_tag(app, thread->string, thread->valuestring);
		} else if (cJSON_IsObject(thread)) {
			__parse_thread_qos_obj(app, thread->string, thread);
		}
	}
}

/*
 * App config parsing function.
 */
static void __parse_app_config(const char *json_string)
{
	cJSON *root = cJSON_Parse(json_string);
	if (!root) {
		LOG_ERROR("Invalid JSON format");
		return;
	}

	/* We identify apps by their cmdline */
	cJSON *app_node = NULL;
	cJSON_ArrayForEach(app_node, root) {
		void *app;

		LOG_INFO("app cmdline: %s", app_node->string);

		app = create_app_config(app_node->string);
		if (!app)
			continue;

		cJSON *version = cJSON_GetObjectItemCaseSensitive(app_node, "version");
		cJSON *period = cJSON_GetObjectItemCaseSensitive(app_node, "period");
		cJSON *qos = cJSON_GetObjectItemCaseSensitive(app_node, "qos");

		if (cJSON_IsString(version)) {
			LOG_INFO("  Version: %s", version->valuestring);
		}
		if (cJSON_IsNumber(period)) {
			LOG_INFO("  Period: %d", period->valueint);
			add_app_period(app, period->valueint);
		}
		if (cJSON_IsString(qos)) {
			LOG_INFO("  QoS: %s", qos->valuestring);
			add_app_qos_tag(app, qos->valuestring);
		}

		__parse_cookies(app, NULL, app_node, true);
		__parse_cookies(app, NULL, app_node, false);

		cJSON *thread_qos = cJSON_GetObjectItemCaseSensitive(app_node, "thread_qos");
		if (cJSON_IsObject(thread_qos))
			__parse_thread_qos(app, thread_qos);
	}

	cJSON_Delete(root);
}

static void __parse_sched_qos(char *qos_tag, const cJSON *sched_qos)
{
	cJSON *attr = NULL;
	cJSON_ArrayForEach(attr, sched_qos) {
		if (cJSON_IsNumber(attr)) {
			LOG_INFO("   sched_qos_type: %s, value: %d", attr->string, attr->valueint);
			parse_thread_qos_mapping_sched_qos(qos_tag, attr->string, attr->valueint, 0);
		} else {
			LOG_ERROR(" Unknown sched_attr type: %s", attr->string);
		}
	}
}

/*
 * QoS Mappings parsing function.
 */
static void __parse_qos_mappings(const char *json_string)
{
	cJSON *root = cJSON_Parse(json_string);
	if (!root) {
		LOG_ERROR("Invalid JSON format");
		return;
	}

	cJSON *qos_node = NULL;
	cJSON_ArrayForEach(qos_node, root) {
		LOG_INFO("QoS Tag: %s", qos_node->string);

		cJSON *attr = NULL;
		cJSON_ArrayForEach(attr, qos_node) {
			if (cJSON_IsNumber(attr)) {
				LOG_INFO("  %s: %d", attr->string, attr->valueint);
				parse_thread_qos_mapping_int(qos_node->string,
							     attr->string, attr->valueint);
			} else if (cJSON_IsString(attr)) {
				LOG_INFO("  %s: %s", attr->string, attr->valuestring);
				parse_thread_qos_mapping_str(qos_node->string,
							     attr->string, attr->valuestring);
			} else if (strcmp(attr->string, "sched_qos") == 0){
				__parse_sched_qos(qos_node->string, attr);
			} else {
				LOG_ERROR(" Unknown sched_attr type: %s", attr->string);
			}
		}
	}

	cJSON_Delete(root);
}

/*
 * Sched Profiles parsing function.
 */
static void __parse_sched_profiles(const char *json_string)
{
	cJSON *root = cJSON_Parse(json_string);
	if (!root) {
		LOG_ERROR("Invalid JSON format");
		return;
	}

	cJSON *profile = NULL;
	cJSON *node = NULL;
	cJSON_ArrayForEach(profile, root) {
		void *sched_profile;

		LOG_INFO("Sched Profile: %s", profile->string);

		sched_profile = create_sched_profile(profile->string);
		if (!sched_profile)
			continue;

		cJSON *debugfs = cJSON_GetObjectItemCaseSensitive(profile, "debugfs");
		cJSON *cpufreq = cJSON_GetObjectItemCaseSensitive(profile, "cpufreq");
		cJSON *sysfs = cJSON_GetObjectItemCaseSensitive(profile, "sysfs");
		cJSON *sysctl = cJSON_GetObjectItemCaseSensitive(profile, "sysctl");

		if (!debugfs || !cpufreq) {
			LOG_ERROR("Incomplete sched profile spec");
			continue;
		}

		LOG_INFO("  debugfs");
		cJSON_ArrayForEach(node, debugfs) {
			if (cJSON_IsArray(node)) {
				cJSON *val = NULL;
				cJSON_ArrayForEach(val, node) {
					if (cJSON_IsString(val)) {
						LOG_INFO("	- %s: %s", node->string, val->valuestring);
						sched_profiles_add_debugfs(sched_profile, node->string, val->valuestring);
					} else {
						LOG_ERROR("%s value must be a string", node->string);
					}
				}
			} else if (cJSON_IsString(node)) {
				LOG_INFO("	- %s: %s", node->string, node->valuestring);
				sched_profiles_add_debugfs(sched_profile, node->string, node->valuestring);
			} else {
				LOG_ERROR("%s value must be a string", node->string);
			}
		}

		LOG_INFO("  cpufreq");
		cJSON_ArrayForEach(node, cpufreq) {
			if (cJSON_IsArray(node)) {
				cJSON *val = NULL;
				cJSON_ArrayForEach(val, node) {
					if (cJSON_IsString(val)) {
						LOG_INFO("	- %s: %s", node->string, val->valuestring);
						sched_profiles_add_cpufreq(sched_profile, node->string, val->valuestring);
					} else {
						LOG_ERROR("%s value must be a string", node->string);
					}
				}
			} else if (cJSON_IsString(node)) {
				LOG_INFO("	- %s: %s", node->string, node->valuestring);
				sched_profiles_add_cpufreq(sched_profile, node->string, node->valuestring);
			} else {
				LOG_ERROR("%s value must be a string", node->string);
			}
		}

		LOG_INFO("  sysfs");
		cJSON_ArrayForEach(node, sysfs) {
			if (cJSON_IsArray(node)) {
				cJSON *val = NULL;
				cJSON_ArrayForEach(val, node) {
					if (cJSON_IsString(val)) {
						LOG_INFO("	- %s: %s", node->string, val->valuestring);
						sched_profiles_add_sysfs(sched_profile, node->string, val->valuestring);
					} else {
						LOG_ERROR("%s value must be a string", node->string);
					}
				}
			} else if (cJSON_IsString(node)) {
				LOG_INFO("	- %s: %s", node->string, node->valuestring);
				sched_profiles_add_sysfs(sched_profile, node->string, node->valuestring);
			} else {
				LOG_ERROR("%s value must be a string", node->string);
			}
		}

		LOG_INFO("  sysctl");
		cJSON_ArrayForEach(node, sysctl) {
			if (cJSON_IsArray(node)) {
				cJSON *val = NULL;
				cJSON_ArrayForEach(val, node) {
					if (cJSON_IsString(val)) {
						LOG_INFO("	- %s: %s", node->string, val->valuestring);
						sched_profiles_add_sysctl(sched_profile, node->string, val->valuestring);
					} else {
						LOG_ERROR("%s value must be a string", node->string);
					}
				}
			} else if (cJSON_IsString(node)) {
				LOG_INFO("	- %s: %s", node->string, node->valuestring);
				sched_profiles_add_sysctl(sched_profile, node->string, node->valuestring);
			} else {
				LOG_ERROR("%s value must be a string", node->string);
			}
		}
	}

	cJSON_Delete(root);
}

/* TODO can we do better file type checking? */
static bool is_json_file(const char *filename) {
	const char *ext = strrchr(filename, '.');

	return (ext && strcmp(ext, ".json") == 0);
}

/* Convert json to a string to be consumed by cJSON */
static char *read_config_file(const char *config) {
	char full_path[1024];
	FILE *fp;

	snprintf(full_path, sizeof(full_path), "%s/%s", sqos_opts.configs_path, config);
	LOG_INFO("Reading %s", full_path);

	fp = fopen(full_path, "rb");
	if (!fp)
		return NULL;

	fseek(fp, 0, SEEK_END);
	long length = ftell(fp);
	fseek(fp, 0, SEEK_SET);

	char *buffer = malloc(length + 1);
	if (buffer) {
		size_t ret = fread(buffer, 1, length, fp);
		if (ret != length)
			goto error;
		buffer[length] = '\0';
	}
	fclose(fp);
	return buffer;
error:
	free(buffer);
	return NULL;
}

static void __parse_global_cookies(const char *json_string)
{
	cJSON *root = cJSON_Parse(json_string);
	if (!root) {
		LOG_ERROR("Invalid JSON format");
		return;
	}

	const char *name;
	const char *qos;

	if (cJSON_IsArray(root)) {
		cJSON *item = NULL;
		cJSON_ArrayForEach(item, root) {
			if (__parse_cookie_tuple(item, &qos, &name))
				add_global_cookie(qos, name);
		}
	} else if (cJSON_IsObject(root)) {
		cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "global_cookies");
		if (!list)
			list = cJSON_GetObjectItemCaseSensitive(root, "cookies");

		if (cJSON_IsArray(list)) {
			cJSON *item = NULL;
			cJSON_ArrayForEach(item, list) {
				if (__parse_cookie_tuple(item, &qos, &name))
					add_global_cookie(qos, name);
			}
		} else if (__parse_cookie_tuple(root, &qos, &name)) {
			add_global_cookie(qos, name);
		}
	}

	cJSON_Delete(root);
}

static void parse_configs_dir(const char *subdir, void (*parse_fn)(const char *))
{
	char full_path[1024];
	struct dirent *entry;
	DIR *dp;

	snprintf(full_path, sizeof(full_path), "%s/%s", sqos_opts.configs_path, subdir);

	dp = opendir(full_path);
	if (dp == NULL)
		return;

	while ((entry = readdir(dp))) {
		if (is_json_file(entry->d_name)) {
			char *contents;

			snprintf(full_path, sizeof(full_path), "%s/%s", subdir, entry->d_name);
			LOG_INFO("processing: %s", full_path);

			contents = read_config_file(full_path);
			if (contents) {
				parse_fn(contents);
				free(contents);
			}
		}
	}
	closedir(dp);
}

/*
 * Iterate and read global cookie files.
 */
void parse_global_cookies(void)
{
	parse_configs_dir(GLOBAL_COOKIES_PATH, __parse_global_cookies);
}

/*
 * Iterate and read app config files.
 */
void parse_app_configs(void)
{
	parse_configs_dir(APP_CONFIGS_PATH, __parse_app_config);
}

/*
 * Read qos mappings file.
 */
void parse_qos_mappings(void)
{
	char *qos_mapping = read_config_file(QOS_MAPPINGS_FILE);
	if (qos_mapping) {
		__parse_qos_mappings(qos_mapping);
		free(qos_mapping);
	}
}


/*
 * Read sched profiles file.
 */
void parse_sched_profiles(void)
{
	char *profiles = read_config_file(SCHED_PROFILES_FILE);
	if (profiles) {
		__parse_sched_profiles(profiles);
		free(profiles);
	}
}

void parse_all_configs(void)
{
	parse_app_configs();
	parse_qos_mappings();
	parse_sched_profiles();
}
