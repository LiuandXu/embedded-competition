#include "cloud_mqtt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "mqtt_client.h"
#include "esp_log.h"

static const char *TAG = "cloud_mqtt";

#define MQTT_CONNECTED_BIT  BIT0

static EventGroupHandle_t s_mqtt_event_group;
static esp_mqtt_client_handle_t s_client = NULL;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch (event->event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "MQTT connected to Bemfa cloud");
        xEventGroupSetBits(s_mqtt_event_group, MQTT_CONNECTED_BIT);
        /* 订阅主题 */
        esp_mqtt_client_subscribe(s_client, MQTT_TOPIC, 0);
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "MQTT disconnected");
        xEventGroupClearBits(s_mqtt_event_group, MQTT_CONNECTED_BIT);
        break;

    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG, "Subscribed to topic: %s, msg_id=%d", MQTT_TOPIC, event->msg_id);
        break;

    case MQTT_EVENT_PUBLISHED:
        ESP_LOGI(TAG, "Message published, msg_id=%d", event->msg_id);
        break;

    case MQTT_EVENT_DATA:
        ESP_LOGI(TAG, "Received message on topic: %.*s", event->topic_len, event->topic);
        ESP_LOGI(TAG, "Data: %.*s", event->data_len, event->data);
        break;

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT error event");
        break;

    default:
        break;
    }
}

esp_err_t cloud_mqtt_init(void)
{
    s_mqtt_event_group = xEventGroupCreate();

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
        .credentials.client_id = MQTT_CLIENT_ID,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (s_client == NULL) {
        ESP_LOGE(TAG, "MQTT client init failed");
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_err_t err = esp_mqtt_client_start(s_client);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MQTT client start failed");
        return err;
    }

    ESP_LOGI(TAG, "MQTT client started, connecting to %s", MQTT_BROKER_URI);

    /* 等待连接 */
    EventBits_t bits = xEventGroupWaitBits(s_mqtt_event_group,
            MQTT_CONNECTED_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(15000));

    if (bits & MQTT_CONNECTED_BIT) {
        ESP_LOGI(TAG, "Connected to Bemfa cloud");
        return ESP_OK;
    } else {
        ESP_LOGW(TAG, "MQTT connection timeout, will retry in background");
        return ESP_OK;  /* 允许后台继续重试 */
    }
}

esp_err_t cloud_mqtt_publish(const char *msg)
{
    if (s_client == NULL) {
        ESP_LOGE(TAG, "MQTT client not initialized");
        return ESP_FAIL;
    }

    int msg_id = esp_mqtt_client_publish(s_client, MQTT_TOPIC, msg, 0, 0, 0);
    if (msg_id < 0) {
        ESP_LOGE(TAG, "MQTT publish failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Published: %s (msg_id=%d)", msg, msg_id);
    return ESP_OK;
}

int cloud_mqtt_is_connected(void)
{
    if (s_mqtt_event_group == NULL) return 0;
    EventBits_t bits = xEventGroupGetBits(s_mqtt_event_group);
    return (bits & MQTT_CONNECTED_BIT) ? 1 : 0;
}
