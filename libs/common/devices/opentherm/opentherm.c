// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Copyright (C) 2025-2026, Tzvetomir Stoyanov <tz.stoyanov@gmail.com>
 */

#include <stdio.h>
#include <stdarg.h>

#include "herak_sys.h"
#include "common_internal.h"

#include "base64.h"
#include "params.h"

#include "opentherm.h"

static void opentherm_debug_set(uint32_t debug, void *context)
{
	opentherm_context_t *ctx = (opentherm_context_t *)context;

	ctx->log_mask = debug;
}

bool opentherm_log(void *context)
{
	opentherm_context_t *ctx = (opentherm_context_t *)context;
	static bool in_progress;

	if (!in_progress) {
		opentherm_dev_pio_log(&ctx->pio);
		in_progress = true;
	} else {
		in_progress = opentherm_dev_log(ctx);
	}

	return !in_progress;
}

static void opentherm_run(void *context)
{
	opentherm_context_t *ctx = (opentherm_context_t *)context;

	opentherm_dev_run(ctx);
	opentherm_mqtt_send(ctx);
}

static void opentherm_data_init(opentherm_data_t *data)
{
	data->gas_send = true;
	data->config.param.ch_temperature_setpoint = 25.0;
	data->config.param.dhw_temperature_setpoint = 40.0;
	data->config.param.ch_max = 40.0;
	data->config.param.dhw_max = 60.0;
	data->config.ch_soft.sensor_idx = -1;
	data->config.dhw_soft.sensor_idx = -1;
}

static int opentherm_config_get(opentherm_context_t **ctx)
{
	char *rsen_dhw = USER_PRAM_GET(OPENTHERM_RSENS_DHW);
	char *rsen_ch = USER_PRAM_GET(OPENTHERM_RSENS_CH);
	char *config = param_get(OPENTHERM_PINS);
	char *qm = param_get(OPENTHERM_Q);
	int rx_pin, tx_pin;
	char *rest, *tok;
	int ret = -1;
	int res;
	float f;

	if (!config || strlen(config) < 1)
		goto out;
	rest = config;
	tok = strtok_r(rest, ";", &rest);
	rx_pin = (int)strtol(tok, NULL, 10);
	if (!GPIO_IS_VALID(rx_pin))
		goto out;
	tx_pin = (int)strtol(rest, NULL, 10);
	if (!GPIO_IS_VALID(tx_pin))
		goto out;
	(*ctx) = calloc(1, sizeof(opentherm_context_t));
	if (!(*ctx))
		goto out;
	(*ctx)->pio.pio_rx.pin = rx_pin;
	(*ctx)->pio.pio_tx.pin = tx_pin;

	if (qm && strlen(qm) > 1) {
		rest = qm;
		tok = strtok_r(rest, ";", &rest);
		f = 0;
		res = sys_strtof(tok, &f);
		if (!res && f > 0)
			(*ctx)->data.qmin = f / (60*60);	// comvert to l/sec
		f = 0;
		res = sys_strtof(rest, &f);
		if (!res && f > 0)
			(*ctx)->data.qmax = f / (60*60);	// comvert to l/sec
	}
#ifdef HAVE_REMOTE_SENSOR
	if (rsen_ch) {
		(*ctx)->data.config.ch_soft.sensor_idx = rsensor_get_index(rsen_ch);
		if ((*ctx)->data.config.ch_soft.sensor_idx < 0)
			hlog_warning(OTHM_MODULE, "Cannot find [%s] remote CH sensor", rsen_ch);
	}

	if (rsen_dhw) {
		(*ctx)->data.config.dhw_soft.sensor_idx = rsensor_get_index(rsen_dhw);
		if ((*ctx)->data.config.dhw_soft.sensor_idx < 0)
			hlog_warning(OTHM_MODULE, "Cannot find [%s] remote DHW sensor", rsen_dhw);
	}
#endif /* HAVE_REMOTE_SENSOR */
	ret = 0;

out:
	free(config);
	free(qm);
	free(rsen_ch);
	free(rsen_dhw);
	return ret;
}

static bool opentherm_init(opentherm_context_t **ctx)
{
	if (opentherm_config_get(ctx))
		return false;

	if (opentherm_dev_pio_init(&(*ctx)->pio))
		goto out_err;

	opentherm_data_init(&((*ctx)->data));
	opentherm_dev_init(*ctx);
	opentherm_mqtt_init(*ctx);

	hlog_info(OTHM_MODULE, "Initialise successfully OpenTherm module");
	return true;

out_err:
	free(*ctx);
	*ctx = NULL;
	return false;
}

void opentherm_register(void)
{
	opentherm_context_t *ctx = NULL;

	if (!opentherm_init(&ctx))
		return;

	ctx->mod.name = OTHM_MODULE;
	ctx->mod.run = opentherm_run;
	ctx->mod.log = opentherm_log;
	ctx->mod.debug = opentherm_debug_set;
	ctx->mod.commands.hooks = opentherm_user_comands_get(&ctx->mod.commands.count);
	ctx->mod.commands.description = "OpenTherm control";
	ctx->mod.context = ctx;

	sys_module_register(&ctx->mod);
}
