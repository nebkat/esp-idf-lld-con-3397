/*
 * Minimal NimBLE peripheral that reproduces
 * "BLE assert lld_con.c 3397, param 00000001 00000000" on ESP32-S3 / ESP32-C3
 * (https://github.com/espressif/esp-idf/issues/15311).
 *
 * It advertises, accepts a connection, and immediately asks the central for new connection
 * parameters. An iPad answers with LL_CONNECTION_UPDATE_IND and then, before that update's
 * instant, sends LL_PHY_UPDATE_IND for 2M. The controller holds only one instant-based
 * procedure per link and asserts in r_lld_con_phys_update.
 */

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "nvs_flash.h"

#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "repro";

static uint8_t own_addr_type;

static void advertise(void);

static int gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            ESP_LOGI(TAG, "connect failed: status=%d", event->connect.status);
            advertise();
            return 0;
        }
        {
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(event->connect.conn_handle, &desc) == 0) {
                const uint8_t *a = desc.peer_id_addr.val;
                ESP_LOGI(TAG, "connect: handle=%d peer=%02x:%02x:%02x:%02x:%02x:%02x",
                         event->connect.conn_handle, a[5], a[4], a[3], a[2], a[1], a[0]);
            }
        }
#if CONFIG_REPRO_REQUEST_CONN_PARAMS
        {
            /* 15 ms interval, no latency, 6 s supervision timeout */
            struct ble_gap_upd_params params = {
                .itvl_min = 12,
                .itvl_max = 12,
                .latency = 0,
                .supervision_timeout = 600,
                .min_ce_len = 0,
                .max_ce_len = 0,
            };
            int rc = ble_gap_update_params(event->connect.conn_handle, &params);
            ESP_LOGI(TAG, "requested connection parameters: rc=%d", rc);
        }
#endif
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnect: reason=0x%x", event->disconnect.reason);
        advertise();
        return 0;

    case BLE_GAP_EVENT_CONN_UPDATE: {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->conn_update.conn_handle, &desc) == 0) {
            ESP_LOGI(TAG, "connection update: status=0x%x interval=%d latency=%d timeout=%d",
                     event->conn_update.status, desc.conn_itvl, desc.conn_latency, desc.supervision_timeout);
        }
        return 0;
    }

    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        ESP_LOGI(TAG, "PHY update: status=%d tx=%d rx=%d",
                 event->phy_updated.status, event->phy_updated.tx_phy, event->phy_updated.rx_phy);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        return 0;

    default:
        return 0;
    }
}

static void advertise(void)
{
    const char *name = ble_svc_gap_device_name();
    struct ble_hs_adv_fields fields = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .name = (uint8_t *)name,
        .name_len = strlen(name),
        .name_is_complete = 1,
    };
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields: %d", rc);
        return;
    }

    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "ble_gap_adv_start: %d", rc);
    }
}

static void on_sync(void)
{
    ESP_ERROR_CHECK(ble_hs_util_ensure_addr(0));
    ESP_ERROR_CHECK(ble_hs_id_infer_auto(0, &own_addr_type));

#if CONFIG_REPRO_PREFER_2M
    uint8_t phys = BLE_GAP_LE_PHY_1M_MASK | BLE_GAP_LE_PHY_2M_MASK;
#else
    uint8_t phys = BLE_GAP_LE_PHY_1M_MASK;
#endif
    int rc = ble_gap_set_prefered_default_le_phy(phys, phys);
    ESP_LOGI(TAG, "default PHY preference 0x%x: rc=%d", phys, rc);

    advertise();
    ESP_LOGI(TAG, "advertising as \"%s\"", ble_svc_gap_device_name());
}

static void on_reset(int reason)
{
    ESP_LOGE(TAG, "host reset: %d", reason);
}

static void host_task(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(nimble_port_init());

    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set("lld-con-3397"));

    nimble_port_freertos_init(host_task);
}
