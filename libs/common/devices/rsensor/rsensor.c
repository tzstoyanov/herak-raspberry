// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Copyright (C) 2026, Tzvetomir Stoyanov <tz.stoyanov@gmail.com>
 */

#include "pico/float.h"
#include "lwjson/lwjson.h"
#include "herak_sys.h"
#include "common_internal.h"

#include "base64.h"
#include "params.h"

#define RSENS_MODULE	"rsensor"
#define RSENS_MAX		10

#define MAX_JSON_TOKENS	20

#define IS_DEBUG(C)	((C)->debug)

struct rsens_context_t;

struct rsensor_t {
	char *name;
	char *topic;
	char *key;
	float val;
	bool valid;
	bool subscribed;
	uint64_t last_data;
	struct rsens_context_t *ctx;
};

struct rsens_context_t {
	sys_module_t mod;
	struct rsensor_t *sensors[RSENS_MAX];
	uint32_t debug;
};

static struct rsens_context_t *__rsens_context;

struct rsens_context_t *rsens_context_get(void)
{
	return __rsens_context;
}

#define TIME_STR	64
static bool rsens_log(void *context)
{
	struct rsens_context_t *ctx = (struct rsens_context_t *)context;
	char time_buff[TIME_STR];
	struct tm date;
	uint64_t now;
	int i;

	now = time_ms_since_boot();
	for (i = 0; i < RSENS_MAX; i++) {
		if (!ctx->sensors[i])
			continue;
		if (ctx->sensors[i]->last_data) {
			time_msec2datetime(&date, now - ctx->sensors[i]->last_data);
			time_date2str(time_buff, TIME_STR, &date);
			hlog_info(RSENS_MODULE, "Sensor %s (%d):  %3.2f%s last data [%s]",
					  ctx->sensors[i]->name, i, ctx->sensors[i]->val,
					  ctx->sensors[i]->valid ? "," : " (invalid),",
					  time_buff);
		} else {
			hlog_info(RSENS_MODULE, "Sensor %s (%d), No valid reading yet",
					  ctx->sensors[i]->name, i);
		}
		hlog_info(RSENS_MODULE, "\ttopic: %s", ctx->sensors[i]->topic);
		if (ctx->sensors[i]->key)
			hlog_info(RSENS_MODULE, "\tkey: %s", ctx->sensors[i]->key);
	}
	return true;
}

static int rsens_json_parse(struct rsensor_t *sens, lwjson_t *lwjson)
{
	const lwjson_token_t *tok;
	float val = 0;
	int ret = -1;

	if (!lwjson)
		goto out;

	/* Find sensor key in JSON */
	tok = lwjson_find(lwjson, sens->key);
	if (!tok) {
		if (IS_DEBUG(sens->ctx))
			hlog_info(RSENS_MODULE, "No valid JSON key [%s]", sens->key);
		return ret;
	}
	switch (tok->type) {
	case LWJSON_TYPE_STRING:
		if (!tok->u.str.token_value || tok->u.str.token_value_len < 1)
			goto out;
		if (sys_strtof(tok->u.str.token_value, &val))
			goto out;
		sens->val = val;
		break;
	case LWJSON_TYPE_NUM_INT:
		sens->val = tok->u.num_int;
		break;
	case LWJSON_TYPE_NUM_REAL:
		if (isnan(tok->u.num_real) || isinf(tok->u.num_real))
			goto out;
		sens->val = tok->u.num_real;
		break;
	default:
		goto out;
	}
	ret = 0;

out:
	if (IS_DEBUG(sens->ctx)) {
		if (!ret)
			hlog_info(RSENS_MODULE, "Found JSON key [%s], type %d, val %f", sens->key, (int)tok->type, sens->val);
		else
			hlog_info(RSENS_MODULE, "No valid JSON value for key [%s]", sens->key);
	}
	return ret;
}

static void rsens_data_cb(void *ctx, char *topic, char *data, int size, lwjson_t *lwjson)
{
	struct rsensor_t *sens = (struct rsensor_t *)ctx;
	int ret = -1;

	UNUSED(topic);

	if (!sens || !data || size < 1)
		return;

	if (sens->key)
		ret = rsens_json_parse(sens, lwjson);
	else
		ret = sys_strtof(data, &sens->val);

	if (!ret) {
		sens->last_data = time_ms_since_boot();
		sens->valid = true;
		if (IS_DEBUG(sens->ctx))
			hlog_info(RSENS_MODULE, "Got %d bytes data for %s on topic %s: [%s] %3.2f",
					  size, sens->name, sens->topic, data, sens->val);
	} else {
		sens->valid = false;
		if (IS_DEBUG(sens->ctx))
			hlog_info(RSENS_MODULE, "Got %d bytes data for %s on topic %s: [%s]: failed to parse data",
					  size, sens->name, sens->topic, data);
	}
}

static void rsens_run(void *context)
{
	struct rsens_context_t *ctx = (struct rsens_context_t *)context;
	int i;

	for (i = 0; i < RSENS_MAX; i++) {
		if (!ctx->sensors[i])
			continue;
		if (!ctx->sensors[i]->subscribed) {
			if (!mqtt_topic_listen(ctx->sensors[i]->topic, rsens_data_cb, ctx->sensors[i], ctx->sensors[i]->key ? true : false))
				ctx->sensors[i]->subscribed = true;
			return;
		}
	}
	if (IS_DEBUG(ctx))
		hlog_info(RSENS_MODULE, "Init completed");

	ctx->mod.run = NULL;
}

static void rsens_run_restore(struct rsens_context_t *ctx)
{
	ctx->mod.run = rsens_run;
}

static void rsens_delete(struct rsens_context_t *ctx, int idx)
{
	if (idx >= RSENS_MAX || !ctx->sensors[idx])
		return;
	free(ctx->sensors[idx]->name);
	free(ctx->sensors[idx]->topic);
	free(ctx->sensors[idx]->key);
	free(ctx->sensors[idx]);
	ctx->sensors[idx] = NULL;
}

static int rsens_add(struct rsens_context_t *ctx, char *name, char *topic, char *key)
{
	int i;

	for (i = 0; i < RSENS_MAX; i++) {
		if (!ctx->sensors[i])
			break;
	}
	if (i >= RSENS_MAX)
		return -1;
	ctx->sensors[i] = calloc(1, sizeof(struct rsensor_t));
	if (!ctx->sensors[i])
		return -1;
	ctx->sensors[i]->name = name;
	ctx->sensors[i]->topic = topic;
	ctx->sensors[i]->key = key;
	ctx->sensors[i]->ctx = ctx;
	return i;
}

static int rsens_add_str(struct rsens_context_t *ctx, char *config)
{
	char *name = NULL, *topic = NULL, *key = NULL;
	char *rest1, *ptok;
	int idx;

	ptok = strtok_r(config, ":", &rest1);
	if (!ptok || !rest1)
		goto out_error;
	name = strdup(ptok);
	if (!name)
		goto out_error;
	ptok = strtok_r(rest1, ":", &rest1);
	if (!ptok)
		goto out_error;
	topic = strdup(ptok);
	if (!topic)
		goto out_error;
	if (rest1) {
		key = strdup(rest1);
		if (!key)
			goto out_error;
	}
	idx = rsens_add(ctx, name, topic, key);
	if (idx < 0)
		goto out_error;
	rsens_run_restore(ctx);
	return idx;

out_error:
	free(name);
	free(topic);
	free(key);
	return -1;

}

static bool rsens_init(struct rsens_context_t **ctx)
{
	char *sensors_cfg = USER_PRAM_GET(REMOTE_SENSOR);
	char *rest, *tok;
	int idx = 0;
	int i;

	(*ctx) = NULL;
	if (!sensors_cfg || strlen(sensors_cfg) < 1)
		goto out_error;

	(*ctx) = calloc(1, sizeof(struct rsens_context_t));
	if ((*ctx) == NULL)
		goto out_error;

	rest = sensors_cfg;
	while ((tok = strtok_r(rest, ";", &rest))) {
		if (rsens_add_str(*ctx, tok) >= 0)
			idx++;
	}
	__rsens_context = (*ctx);
	hlog_info(RSENS_MODULE, "%d remote sensors initialized", idx);
	return true;

out_error:
	free(sensors_cfg);
	if ((*ctx)) {
		for (i = 0; i < RSENS_MAX; i++)
			rsens_delete(*ctx, i);
		free((*ctx));
	}
	return false;
}

static void rsens_debug_set(uint32_t debug, void *context)
{
	struct rsens_context_t *ctx = (struct rsens_context_t *)context;

	if (ctx)
		ctx->debug = debug;
}

static int rsens_generate_config(struct rsens_context_t *ctx)
{
#ifdef HAVE_SYS_CFG_STORE
	char *cfgs[RSENS_MAX];
	char *config = NULL;
	int i, j = 0;
	int s, sz = 0;
	int ret = -1;

	for (i = 0; i < RSENS_MAX; i++)
		cfgs[i] = NULL;
	for (i = 0; i < RSENS_MAX; i++) {
		if (!ctx->sensors[i])
			continue;
		s = sys_asprintf(&cfgs[j], "%s%s:%s%s%s",
			j > 0 ? ";" : "", ctx->sensors[i]->name, ctx->sensors[i]->topic,
			ctx->sensors[i]->key ? ":" : "",
			ctx->sensors[i]->key ? ctx->sensors[i]->key : "");
		if (s > 0)
			sz += s;
		j++;
	}
	if (!sz) {
		ret = 0;
		cfgs_param_del("REMOTE_SENSOR");
		goto out;
	}
	config = calloc(1, sz + 1);
	if (!config)
		goto out;
	s = 0;
	for (i = 0; i < j; i++) {
		if ((sz - s) <= 0)
			break;
		s += snprintf(config + s, (sz + 1) - s, cfgs[i]);
	}
	cfgs_param_set("REMOTE_SENSOR", config);
	ret = 0;
out:
	for (i = 0; i < RSENS_MAX; i++)
		free(cfgs[i]);
	free(config);
	return ret;
#else /* HAVE_SYS_CFG_STORE */
	UNUSED(ctx);
	return 0;
#endif /* HAVE_SYS_CFG_STORE */
}

static int cmd_rsens_dell(cmd_run_context_t *cmd_ctx, char *cmd, char *params, void *user_data)
{
	struct rsens_context_t *ctx = (struct rsens_context_t *)user_data;
	int idx;

	UNUSED(cmd_ctx);
	UNUSED(cmd);

	if (params && params[0] == ':' && strlen(params) >= 2) {
		idx = rsensor_get_index(params + 1);
		if (idx < 1) {
			hlog_warning(RSENS_MODULE, "No sensor with name [%s]\n\r", params + 1);
			return -1;
		}
		rsens_delete(ctx, idx);
	} else {
		for (idx = 0; idx < RSENS_MAX; idx++)
			rsens_delete(ctx, idx);
	}

	rsens_generate_config(ctx);
	return 0;
}

static int cmd_rsens_add(cmd_run_context_t *cmd_ctx, char *cmd, char *params, void *user_data)
{
	struct rsens_context_t *ctx = (struct rsens_context_t *)user_data;
	int ret;

	UNUSED(cmd_ctx);
	UNUSED(cmd);

	if (!params || strlen(params) < 2 || params[0] != ':')
		return -1;
	ret = rsens_add_str(ctx, params + 1);
	if (ret >= 0)
		rsens_generate_config(ctx);
	return 0;
}

static app_command_t rsens_requests[] = {
	{"add", ":<name>:<mqtt topic>[:<value key>] - Add new remote sensor with given <name>",
	  cmd_rsens_add },
	{"dell", "[:<name>] - Delete a remote sensor with given <name>. If <name> is omitted, all sensors are deleted",
	  cmd_rsens_dell }
};

void rsens_register(void)
{
	struct rsens_context_t *ctx = NULL;

	if (!rsens_init(&ctx))
		return;

	ctx->mod.name = RSENS_MODULE;
	ctx->mod.run = rsens_run;
	ctx->mod.log = rsens_log;
	ctx->mod.debug = rsens_debug_set;
	ctx->mod.commands.hooks = rsens_requests;
	ctx->mod.commands.count = ARRAY_SIZE(rsens_requests);
	ctx->mod.commands.description = "Remote Sensor";
	ctx->mod.context = ctx;

	sys_module_register(&ctx->mod);
}

/* API */
int rsensor_get_index(char *name)
{
	struct rsens_context_t *ctx = rsens_context_get();
	int i;

	if (!ctx)
		return -1;

	for (i = 0; i < RSENS_MAX; i++) {
		if (!ctx->sensors[i])
			continue;
		if (strlen(name) != strlen(ctx->sensors[i]->name))
			continue;
		if (strcmp(name, ctx->sensors[i]->name))
			continue;
		return i;
	}

	return -1;
}

char *rsensor_get_name(int idx)
{
	struct rsens_context_t *ctx = rsens_context_get();

	if (!ctx)
		return NULL;

	if (idx < 0 || idx >= RSENS_MAX)
		return NULL;
	if (!ctx->sensors[idx])
		return NULL;

	return ctx->sensors[idx]->name;
}

int rsensor_get_value(int index, float *val)
{
	struct rsens_context_t *ctx = rsens_context_get();

	if (!ctx)
		return -1;

	if (index < 0 || index >= RSENS_MAX)
		return -1;
	if (!ctx->sensors[index])
		return -1;
	if (!ctx->sensors[index]->valid)
		return -1;
	if (val)
		*val = ctx->sensors[index]->val;
	return 0;
}
