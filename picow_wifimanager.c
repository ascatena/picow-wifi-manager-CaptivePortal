#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/apps/httpd.h"
#include "ap_http_server.h"
#include "cJSON.h"
#include "hardware/flash.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"


bool connect_to_wifi_ssid() {

    char flash_buff[256];
    memset(flash_buff,0,256);
    snprintf(flash_buff, 256, "%s",(uint8_t*)(XIP_BASE+FLASH_OFFSET));
    if (!flash_buff) return false;
    cJSON *ssid_pass = cJSON_CreateObject();
    char *ssid;
    char *pass;
    ssid_pass = cJSON_Parse(flash_buff);
    if (ssid_pass) {
        ssid = cJSON_GetStringValue(cJSON_GetObjectItem(ssid_pass, "ssid"));
        pass = cJSON_GetStringValue(cJSON_GetObjectItem(ssid_pass, "pass"));
        
        if (cyw43_arch_init()) {
            printf("Error al inicializar cyw43_arch\n");
            return false;
        }
        cyw43_arch_enable_sta_mode();
        printf("\n\n==============================\n"
            "Conectado a WiFi:%s\n"
                "==============================\n", ssid);
        if (cyw43_arch_wifi_connect_timeout_ms(ssid, pass, CYW43_AUTH_WPA2_AES_PSK, 20000)) { 
            printf("Error en el SSID del WiFi: %s\n", ssid);
            cyw43_arch_deinit();
            return false;
        }
    } else {        
        return false;
    }
    cJSON_Delete(ssid_pass);
    
    ip_addr_t addr = cyw43_state.netif->ip_addr;
    printf("\nConectado! IP: %s\n", ipaddr_ntoa(&addr));
    return true;
}

/**
 * @brief Función de depuración para limpiar las credenciales guardadas.
 * Borra el sector completo de 4096 bytes en el offset configurado.
 */
void debug_clear_flash_credentials() {
    printf("\nDEBUG: Borrando sector de credenciales en Flash...\n");
    
    uint32_t ints = save_and_disable_interrupts();
    flash_range_erase(FLASH_OFFSET, 4096); 
    restore_interrupts(ints);
    
    printf("DEBUG: Flash limpiada con éxito.\n");
}

int main()
{
    stdio_init_all();

/*     // Esperar hasta que el puerto serie USB esté listo
    while (!stdio_usb_connected()) {
        sleep_ms(100);
    }
    printf("¡USB Conectado! Iniciando ...\n"); */

    // Configuración del GPIO 7
    const uint BUTTON_PIN = 7;
    gpio_init(BUTTON_PIN);
    gpio_set_dir(BUTTON_PIN, GPIO_IN);
    gpio_pull_up(BUTTON_PIN);

    uint32_t total_wait_ms = 5000;
    uint32_t check_interval_ms = 100;
    uint32_t press_duration_ms = 0;
    bool triggered = false;

    // Bucle de 5 segundos 
    for (int i = 0; i < (total_wait_ms / check_interval_ms); i++) {
        
        // Si el botón está presionado
        if (gpio_get(BUTTON_PIN) == 0) {
            press_duration_ms += check_interval_ms;
            
            // Si se mantuvo por 2 segundos 
            if (press_duration_ms >= 2000 && !triggered) {
                debug_clear_flash_credentials();
                triggered = true;
                break; 
            }
        } else {
            // Si suelta el botón antes de los 2s, reseteo
            press_duration_ms = 0;
        }
        
        // Feedback serial
        if (i % 10 == 0) {
            printf("\033[2K\033[1GEsperando solicitud de borrado de credenciales: %d s", (total_wait_ms - (i * check_interval_ms)) / 1000);
            fflush(stdout);
        }

        sleep_ms(check_interval_ms);
    }

    if (!triggered) printf("\nNo se detectó solicitud de borrado de credenciales.\nContinuando...\n");

    bool ap_mode = false;
    if (!connect_to_wifi_ssid()) {
        ap_mode = true;
        ap_http_server_start();
    } 


    while(1) {
        static absolute_time_t led_time;
        static int led_on = true;
        if (absolute_time_diff_us(get_absolute_time(), led_time) < 0) {
            if (ap_mode) { 
                led_on = !led_on;
            }
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led_on);
            led_time = make_timeout_time_ms(1000);
        }
        cyw43_arch_poll();
        sleep_ms(1);
    }
   
    ap_http_server_stop();
    return 0;
}