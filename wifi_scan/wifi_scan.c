#include <stdio.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "string.h"
#include "wifi_scan.h"

/**
 * @brief Función de callback invocada por la librería cyw43 cada vez que se detecta una red.
 * * @param env Puntero genérico (contexto) que transporta la estructura SCAN_APS_T.
 * @param result Estructura temporal proporcionada por el SDK con los datos de la red hallada.
 * @return Cantidad actual de redes almacenadas en la estructura.
 */
static int scan_result(void *env, const cyw43_ev_scan_result_t *result) {
    // Recupero el contexto de usuario mediante un cast de void*
    SCAN_APS_T *res_APs = (SCAN_APS_T*) env;

    if (result) {
        // Busco si el SSID ya existe en la lista
        for (int i = 0; i < res_APs->len; i++) {
            if (strcmp(result->ssid, ((res_APs->AP)+i)->ssid) == 0) {
                // Si la red ya existe, actualizo sus datos solo si la señal actual (RSSI) es mejor
                if (result->rssi > ((res_APs->AP)+i)->rssi) 
                    *((res_APs->AP)+i) = *result; 
                return 0;
            }
        }

        // Si es una red nueva, redimensiono dinámicamente el arreglo en el Heap.
        // En la primera red encontrada, realloc recibe NULL y actúa como malloc.
        cyw43_ev_scan_result_t *tmp = (cyw43_ev_scan_result_t*) realloc(res_APs->AP, sizeof(cyw43_ev_scan_result_t)*(res_APs->len+1));
        
        if (tmp) {
            res_APs->len += 1; // Incremento el contador de redes
            res_APs->AP = tmp; // Actualizo el puntero base al nuevo bloque de memoria
            *(res_APs->AP + res_APs->len - 1) = *result; // Copio los datos del resultado al final del arreglo
        }
    } 
   
    return res_APs->len;
}

/**
 * @brief Orquestador del escaneo de redes WiFi.
 * * @param aps Puntero a la estructura donde se volcarán los resultados.
 * @param timeout Tiempo máximo de espera para el escaneo en milisegundos.
 * @return true si el escaneo se completó exitosamente, false en caso contrario.
 */
bool scan_aps(SCAN_APS_T* aps, uint32_t timeout) { 
    // !!!! Nota: Es mandatorio haber inicializado el hardware (STA o AP mode) previamente. !!!!
    bool ret = false;
    
    // Limpio cualquier dato previo en el puntero de resultados
    aps = realloc(aps,0);
    
    cyw43_wifi_scan_options_t scan_options = {0};

    // Inicio el proceso asíncrono. Paso 'aps' como contexto (env) y 'scan_result' como callback.
    // 'cyw43_state' es el recurso global del SDK que mantiene el estado del hardware.
    int err = cyw43_wifi_scan(&cyw43_state, &scan_options, aps, scan_result);
    
    if (err == 0) {
        printf("\nPerforming wifi scan\n");
        absolute_time_t scan_timeout = make_timeout_time_ms(timeout);
        
        // Bucle de espera activa (polling)
        while(absolute_time_diff_us(get_absolute_time(), scan_timeout) > 0) {
            
            // Verifico si la librería ya terminó de saltar por todos los canales WiFi
            if (!cyw43_wifi_scan_active(&cyw43_state)) {
                // El escaneo terminó. Imprimo la lista que el callback fue llenando.
                for (int i = 0; i < aps->len; i++) {
                    printf("%d.. ssid: %-32s rssi: %4d chan: %3d mac: %02x:%02x:%02x:%02x:%02x:%02x sec: %u\n",
                        i, (aps->AP+i)->ssid, (aps->AP+i)->rssi, (aps->AP+i)->channel,
                        (aps->AP+i)->bssid[0], (aps->AP+i)->bssid[1], (aps->AP+i)->bssid[2], 
                        (aps->AP+i)->bssid[3], (aps->AP+i)->bssid[4], (aps->AP+i)->bssid[5],
                        (aps->AP+i)->auth_mode);
                }
                ret = true;
                break;
            }
            
            // Función CRÍTICA: Permite que el procesador atienda los eventos del chip WiFi y lwIP.
            // Sin este poll, el callback 'scan_result' nunca se dispararía.
            cyw43_arch_poll();
            sleep_ms(1);
        }
        ret = false; // El timeout expiró antes de terminar
    } else {
        printf("Failed to start scan: %d\n", err);
        ret = false;
    }
    
    return ret;
}