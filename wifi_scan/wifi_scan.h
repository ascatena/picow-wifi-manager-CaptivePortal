#ifndef __WIFI_SCAN_H_
#define _WIFI_SCAN_H_

#include "pico/stdlib.h"

/**
 * @brief Estructura de control para el almacenamiento dinámico de redes escaneadas.
 * * Esta estructura actúa como el contenedor principal (contexto) que se desplaza
 * entre la función de inicio de escaneo y la función de callback.
 */
typedef struct SCAN_APS_T_ {
    uint16_t len;                  // Cantidad de redes únicas almacenadas actualmente.
    cyw43_ev_scan_result_t *AP;    // Puntero base al arreglo dinámico en el Heap (redimensionado vía realloc).
} SCAN_APS_T;

/**
 * @brief Realiza un escaneo de redes WiFi cercanas y almacena los resultados.
 * * La función bloquea la ejecución durante el tiempo de 'timeout' o hasta que 
 * el chip CYW43 finalice el escaneo, procesando los resultados de forma asíncrona
 * mediante un callback interno que gestiona la memoria de 'aps'.
 * * @param aps Puntero a la estructura donde se persistirán los resultados.
 * @param timeout Tiempo máximo en milisegundos para esperar la respuesta del hardware.
 * @return true si se completó el escaneo, false si hubo error o timeout.
 */
bool scan_aps(SCAN_APS_T* aps, uint32_t timeout);

#endif // __WIFI_SCAN_H_