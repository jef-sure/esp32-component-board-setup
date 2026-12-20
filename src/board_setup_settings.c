/* What is kept in NVS: the settings of the form, the request for the next boot, the network put aside. */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "board_setup_form_priv.h"
#include "board_setup_priv.h"

static const char *TAG = "board_setup";

#define NVS_FORMS "board_setup" /* a key a form, its name */
#define NVS_STATE "board_setup_st"
#define KEY_BOOT  "boot"

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

bool board_setup_failed(const char *call, esp_err_t err)
{
    if (err != ESP_OK) ESP_LOGE(TAG, "%s: %s", call, esp_err_to_name(err));
    return err != ESP_OK;
}

bool board_setup_nvs(void)
{
    static bool ready;
    if (ready) return true;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        if (board_setup_failed("nvs_flash_erase", nvs_flash_erase())) return false;
        err = nvs_flash_init();
    }
    ready = !board_setup_failed("nvs_flash_init", err);
    return ready;
}

/* A record of any size; NULL when there is none. */
static uint8_t *read_record(const char *name, size_t *size)
{
    nvs_handle_t nvs;
    uint8_t     *record = NULL;
    *size               = 0;
    if (!board_setup_nvs() || nvs_open(NVS_FORMS, NVS_READONLY, &nvs) != ESP_OK) return NULL;
    if (nvs_get_blob(nvs, name, NULL, size) == ESP_OK && *size) {
        record = malloc(*size);
        if (record && nvs_get_blob(nvs, name, record, size) != ESP_OK) {
            free(record);
            record = NULL;
        }
    }
    nvs_close(nvs);
    if (!record) *size = 0;
    return record;
}

/* With the mutex taken: the settings read once, at the first call for them. */
static void read_once(const board_setup_form_t *form)
{
    size_t size;
    if (*form->read) return;
    uint8_t *record = read_record(form->name, &size);
    board_setup_form_unrecord(form, form->kept, record, size);
    free(record);
    *form->read = true;
}

void board_setup_form_get(const board_setup_form_t *form, void *out)
{
    pthread_mutex_lock(&mutex);
    read_once(form);
    memcpy(out, form->kept, form->size);
    pthread_mutex_unlock(&mutex);
}

static esp_err_t write_record(const board_setup_form_t *form, const void *values)
{
    const size_t size   = board_setup_form_record(form, values, NULL);
    uint8_t     *record = malloc(size);
    nvs_handle_t nvs;
    if (!record) return ESP_ERR_NO_MEM;
    board_setup_form_record(form, values, record);
    esp_err_t err = board_setup_nvs() ? nvs_open(NVS_FORMS, NVS_READWRITE, &nvs) : ESP_FAIL;
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, form->name, record, size);
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    free(record);
    return err;
}

esp_err_t board_setup_form_put(const board_setup_form_t *form, const void *in)
{
    void *values = malloc(form->size);
    if (!values) return ESP_ERR_NO_MEM;
    memcpy(values, in, form->size);
    board_setup_form_tidy(form, values);
    pthread_mutex_lock(&mutex);
    read_once(form);
    esp_err_t err = ESP_OK;
    if (!board_setup_form_equal(form, values, form->kept)) {
        err = write_record(form, values);
        if (err == ESP_OK) memcpy(form->kept, values, form->size);
    }
    pthread_mutex_unlock(&mutex);
    free(values);
    board_setup_failed("the settings are not kept", err);
    return err;
}

void board_setup_form_erase(const board_setup_form_t *form)
{
    nvs_handle_t nvs;
    pthread_mutex_lock(&mutex);
    if (board_setup_nvs() && !board_setup_failed("nvs_open", nvs_open(NVS_FORMS, NVS_READWRITE, &nvs))) {
        esp_err_t err = nvs_erase_key(nvs, form->name);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_commit(nvs);
        board_setup_failed("nvs_erase_key", err);
        nvs_close(nvs);
    }
    board_setup_form_start(form, form->kept);
    *form->read = true;
    pthread_mutex_unlock(&mutex);
}

bool board_setup_boot_ask(board_setup_boot_t boot)
{
    nvs_handle_t nvs;
    if (!board_setup_nvs() || board_setup_failed("nvs_open", nvs_open(NVS_STATE, NVS_READWRITE, &nvs))) return false;
    esp_err_t err = nvs_set_u8(nvs, KEY_BOOT, (uint8_t)boot);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return !board_setup_failed("the request for the next boot", err);
}

board_setup_boot_t board_setup_boot_take(void)
{
    nvs_handle_t nvs;
    uint8_t      boot = BOARD_SETUP_BOOT_PROGRAM;
    if (nvs_open(NVS_STATE, NVS_READWRITE, &nvs) != ESP_OK) return BOARD_SETUP_BOOT_PROGRAM;
    if (nvs_get_u8(nvs, KEY_BOOT, &boot) == ESP_OK) {
        nvs_erase_key(nvs, KEY_BOOT);
        nvs_commit(nvs);
    }
    nvs_close(nvs);
    return boot == BOARD_SETUP_BOOT_SETTINGS || boot == BOARD_SETUP_BOOT_PHONE ? (board_setup_boot_t)boot : BOARD_SETUP_BOOT_PROGRAM;
}

#if CONFIG_BOARD_SETUP_BLE
bool board_setup_aside_put(const void *data, size_t size)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_STATE, NVS_READWRITE, &nvs) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(nvs, "aside", data, size);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return !board_setup_failed("the network put aside", err);
}

bool board_setup_aside_take(void *data, size_t size)
{
    nvs_handle_t nvs;
    size_t       has = size;
    if (nvs_open(NVS_STATE, NVS_READWRITE, &nvs) != ESP_OK) return false;
    const esp_err_t err = nvs_get_blob(nvs, "aside", data, &has);
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        nvs_erase_key(nvs, "aside");
        nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err == ESP_OK && has == size;
}
#endif
