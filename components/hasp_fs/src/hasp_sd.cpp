#include "hasp_sd.hpp"

#include "sdkconfig.h"

#include <sys/stat.h>

static constexpr const char *MOUNT_POINT = "/sdcard";

#if CONFIG_OPENHASP_SDCARD

#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

#include <cstring>
#include <memory>
#include <mutex>

static const char *TAG = "HASP_SD";

namespace {

constexpr auto SPI_HOST = static_cast<spi_host_device_t>(CONFIG_OPENHASP_SDCARD_SPI_HOST - 1);

std::mutex g_mutex;
HaspSdHooks g_hooks = {};
sdmmc_card_t *g_card = nullptr;
bool g_bus_ready = false;

esp_err_t init_bus()
{
    if (g_bus_ready)
        return ESP_OK;

    spi_bus_config_t bus = {};
    bus.mosi_io_num = CONFIG_OPENHASP_SDCARD_MOSI;
    bus.miso_io_num = CONFIG_OPENHASP_SDCARD_MISO;
    bus.sclk_io_num = CONFIG_OPENHASP_SDCARD_CLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4096;
    const esp_err_t err = spi_bus_initialize(SPI_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)  // the Board Manager may have set it up already
        return err;

    // Without a card nothing drives this line
    gpio_set_pull_mode(static_cast<gpio_num_t>(CONFIG_OPENHASP_SDCARD_MISO), GPIO_PULLUP_ONLY);
    g_bus_ready = true;
    return ESP_OK;
}

// The driver cannot control a card select on an I/O expander. Leaving the card selected all the time is not enough:
// a single disturbed clock would shift every following command, and only the select line starts a new one.
esp_err_t transaction_with_select(int device, sdmmc_command_t *cmd)
{
    esp_err_t err = g_hooks.select(true);
    if (err == ESP_OK)
        err = sdspi_host_do_transaction(device, cmd);
    const esp_err_t released = g_hooks.select(false);
    return err != ESP_OK ? err : released;
}

// A card enters SPI mode only after 74 clocks with its select line high
esp_err_t wake()
{
    esp_err_t err = g_hooks.select(false);
    if (err != ESP_OK)
        return err;

    spi_device_interface_config_t cfg = {};
    cfg.clock_speed_hz = 400 * 1000;
    cfg.spics_io_num = -1;
    cfg.queue_size = 1;
    spi_device_handle_t dev = nullptr;
    if ((err = spi_bus_add_device(SPI_HOST, &cfg, &dev)) != ESP_OK)
        return err;

    for (int i = 0; i < 4 && err == ESP_OK; ++i) {
        spi_transaction_t t = {};
        t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
        t.length = 32;
        memset(t.tx_data, 0xff, sizeof(t.tx_data));
        err = spi_device_polling_transmit(dev, &t);
    }
    spi_bus_remove_device(dev);
    return err;
}

sdmmc_host_t host_config(int freq_khz)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI_HOST;
    host.max_freq_khz = freq_khz;
    if (g_hooks.select)
        host.do_transaction = transaction_with_select;
    return host;
}

sdspi_device_config_t slot_config()
{
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI_HOST;
    slot.gpio_cs = static_cast<gpio_num_t>(CONFIG_OPENHASP_SDCARD_CS);
    return slot;
}

/**
 * Starts the card and reads a few sectors. Some cards answer at a clock that is too fast for their data, and
 * mounting alone would not tell that from a missing FAT32.
 */
esp_err_t probe(int freq_khz)
{
    esp_err_t err = g_hooks.select ? wake() : ESP_OK;
    if (err != ESP_OK)
        return err;

    sdmmc_host_t host = host_config(freq_khz);
    const sdspi_device_config_t slot = slot_config();
    sdspi_dev_handle_t device;
    if ((err = sdspi_host_init_device(&slot, &device)) != ESP_OK)
        return err;
    host.slot = device;

    std::unique_ptr<sdmmc_card_t> card(new sdmmc_card_t{});
    constexpr size_t SECTORS = 4;
    void *data = heap_caps_malloc(SECTORS * 512, MALLOC_CAP_DMA);
    if (!data) {
        err = ESP_ERR_NO_MEM;
    } else if ((err = sdmmc_card_init(&host, card.get())) == ESP_ERR_TIMEOUT) {
        err = ESP_ERR_NOT_FOUND;
    } else if (err == ESP_OK) {
        for (size_t i = 0; i < 8 && err == ESP_OK; ++i)
            err = sdmmc_read_sectors(card.get(), data, i * SECTORS, SECTORS);
        sdmmc_card_deinit(card.get());
    }
    heap_caps_free(data);
    sdspi_host_remove_device(device);
    return err;
}

esp_err_t mount()
{
    esp_err_t err = init_bus();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus: %s", esp_err_to_name(err));
        return err;
    }

    // The driver reports a missing card as an error, for us it is a normal state
    static const char *const noisy[] = {
        "vfs_fat_sdmmc", "sdmmc_sd", "sdmmc_cmd", "sdmmc_common", "sdmmc_init", "sdspi_transaction", "diskio_sdmmc"
    };
    for (const char *tag : noisy)
        esp_log_level_set(tag, ESP_LOG_NONE);

    // Some cards and slots need a slower clock
    int freq_khz = CONFIG_OPENHASP_SDCARD_FREQ_KHZ;
    while ((err = probe(freq_khz)) != ESP_OK && err != ESP_ERR_NOT_FOUND && freq_khz > 2000) {
        ESP_LOGW(TAG, "Cannot read the card at %d kHz: %s", freq_khz, esp_err_to_name(err));
        freq_khz /= 2;
    }

    if (err == ESP_OK) {
        const sdmmc_host_t host = host_config(freq_khz);
        const sdspi_device_config_t slot = slot_config();
        esp_vfs_fat_mount_config_t cfg = {};
        cfg.format_if_mount_failed = false;  // never erase somebody's card
        cfg.max_files = 8;
        err = esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot, &cfg, &g_card);
        if (err == ESP_FAIL)
            err = ESP_ERR_NOT_SUPPORTED;
    }
    for (const char *tag : noisy)
        esp_log_level_set(tag, static_cast<esp_log_level_t>(CONFIG_LOG_DEFAULT_LEVEL));

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Card %.8s, %llu MB, %d kHz", g_card->cid.name,
            static_cast<unsigned long long>(g_card->csd.capacity) * g_card->csd.sector_size / (1024 * 1024),
            g_card->real_freq_khz);
        return ESP_OK;
    }
    g_card = nullptr;
    ESP_LOGW(TAG, "%s",
        err == ESP_ERR_NOT_FOUND       ? "No card"
        : err == ESP_ERR_NOT_SUPPORTED ? "The card has no FAT32 file system"
                                       : esp_err_to_name(err));
    return err;
}

}  // namespace

esp_err_t hasp_sd_init(const HaspSdHooks &hooks)
{
    g_hooks = hooks;
    return hasp_sd_refresh();
}

bool hasp_sd_supported()
{
    return true;
}

esp_err_t hasp_sd_refresh()
{
    std::lock_guard<std::mutex> guard(g_mutex);

    if (g_card) {
        if (sdmmc_get_status(g_card) == ESP_OK)
            return ESP_OK;

        ESP_LOGW(TAG, "Card removed");
        if (g_hooks.lock && !g_hooks.lock())
            return ESP_ERR_INVALID_STATE;  // LVGL is busy, try again later
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, g_card);
        g_card = nullptr;
        if (g_hooks.unlock)
            g_hooks.unlock();
    }
    return mount();
}

#else

esp_err_t hasp_sd_init(const HaspSdHooks &)
{
    return hasp_sd_refresh();
}

bool hasp_sd_supported()
{
    struct stat st;
    return stat(MOUNT_POINT, &st) == 0;
}

esp_err_t hasp_sd_refresh()
{
    return hasp_sd_supported() ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}

#endif
