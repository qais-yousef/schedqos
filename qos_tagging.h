/* SPDX-License-Identifier: GPL-2.0 */
/* Copyright (C) 2026 Qais Yousef */
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

struct sched_qos_cookie {
	uint32_t type;
	uint32_t cookie;
};

/*
 * Per Task Thread QoS Tag
 *
 * QOS_DEFAULT:
 *
 *	System default behavior, likely mapped to QOS_UTILITY
 *
 * QOS_USER_INTERACTIVE:
 *
 *	Tasks that require immediate response
 *
 * QOS_USER_INITIATED:
 *
 *	Tasks that can tolerate short delays, but require fast response
 *	otherwise
 *
 * QOS_UTILITY:
 *
 *	Tasks that can tolerate long delays, but not prolonged ones
 *
 * QOS_BACKGROUND:
 *
 *	Tasks that don't mind prolonged delays
 */

uint32_t char_to_sched_qos_type(const char *sched_qos_type);
void parse_thread_qos_mapping_str(char *qos_tag, char *attr, char *value);
void parse_thread_qos_mapping_int(char *qos_tag, char *attr, int value);
void parse_thread_qos_mapping_sched_qos(char *qos_tag, char *qos_type, int64_t value, uint32_t cookie);
void apply_thread_qos_tag(pid_t pid, const char *comm, char *qos_tag, uint64_t period,
			  const struct sched_qos_cookie *cookies, size_t nr_cookies);
void init_qos_tagging(void);
void deinit_qos_tagging(void);
