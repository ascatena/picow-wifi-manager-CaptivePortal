#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/apps/httpd.h"
#include "hardware/flash.h"
#include "hardware/watchdog.h"
#include "hardware/sync.h"

#include "ap_http_server.h"
#include "wifi_scan.h"
#include "dhcpserver.h"
#include "dnsserver.h"

SCAN_APS_T *aps;

dhcp_server_t dhcp_server;
dns_server_t dns_server;
#define WIFI_AP_SSID "WIMUMO_AP"
#define WIFI_AP_PASSWORD "wimumo1234"

/* ==== cgi begin ======*/

// Handler dedicado para redirigir al Portal
const char *
cgi_handler_captive_portal(int iIndex, int iNumParams, char *pcParam[], char *pcValue[]) {    
    return "/index.shtml";
}

const char *
cgi_handler_wifi_refresh(int iIndex, int iNumParams, char *pcParam[], char *pcValue[]) {
    
    scan_aps(aps, 20000);
    return "/index.shtml";

}

static const tCGI cgi_handlers[] = {
  //* Html request for "/wifi_refresh.cgi" will start cgi_handler_wifi_refresh 
  { "/wifi_refresh.cgi", cgi_handler_wifi_refresh },

  // --- URLs de Detección de Portal Cautivo ---
  // Android y Chrome
  { "/generate_204", cgi_handler_captive_portal },
  { "/gen_204", cgi_handler_captive_portal },
  // Apple (iOS / macOS)
  { "/hotspot-detect.html", cgi_handler_captive_portal },
  { "/canonical.html", cgi_handler_captive_portal },
  { "/success.html", cgi_handler_captive_portal },
  // Windows
  { "/ncsi.txt", cgi_handler_captive_portal },
  { "/connecttest.txt", cgi_handler_captive_portal },
  { "/redirect",cgi_handler_captive_portal },
  { "/success.txt", cgi_handler_captive_portal },
};
/* ==== cgi end ======*/

/*===== Método POST =====*/
// Estructura de control para las peticiones POST.
typedef struct HTTP_POST_SERVER_T_ {
    void *current_connection;     // Identificador de la conexión actual.
    char ssid[WIFI_PASS_BUFSIZE]; // Buffer para el SSID.
    char pass[WIFI_PASS_BUFSIZE]; // Buffer para la contraseña.
    bool post_recv;               // Flag de recepción de datos POST.
 } HTTP_POST_SERVER_T;

HTTP_POST_SERVER_T *server = NULL;

/**
 * @brief Decodifica caracteres especiales de una URL. 
 * @param str Cadena de entrada a decodificar.
 * @return char* Puntero a la cadena ya procesada.
 */
char* urldecode(char* str) {
    char tmpstr[WIFI_PASS_BUFSIZE];
    int j = 0;
    int i = 0;
    
    int len = (int)strlen(str);

    while (i < len) {
        if (str[i] == '%' && i + 2 < len) {
            // Manejo de %XX
            char tmpval[5];
            sprintf(tmpval, "0x%c%c", str[i+1], str[i+2]);
            tmpstr[j] = (char)strtol(tmpval, NULL, 16);
            i += 3;
        } 
        else if (str[i] == '+') {
            // ASIGNACIÓN DIRECTA: El '+' 
            tmpstr[j] = ' '; 
            i++;
        } 
        else {
            tmpstr[j] = str[i];
            i++;
        }
        j++;
    }
    
    tmpstr[j] = '\0';
    strcpy(str, tmpstr);
    return str;
}

/**
 * @brief Guarda las credenciales en la memoria Flash en JSON y reinicia el sistema.
 * * Formatea los datos en JSON y realiza las operaciones de borrado/escritura.
 */
// Marco la función para que se ejecute desde la RAM
void __time_critical_func(save_to_flash)() {
    char flash_buff[256]; 
    
    // Preparo el buffer
    memset(flash_buff, 0, 256); 
    urldecode(server->ssid);
    urldecode(server->pass);   
    sprintf(flash_buff, "{\"ssid\":\"%s\",\"pass\":\"%s\"}", server->ssid, server->pass);

    sleep_ms(100); 

    // Saco las interrupciones 
    uint32_t ints = save_and_disable_interrupts();

    // Borro lo previo y escribo el sector de la flash
    flash_range_erase(FLASH_OFFSET, 4096); 
    flash_range_program(FLASH_OFFSET, (uint8_t *)flash_buff, 256);

    // Restauro las int
    restore_interrupts(ints);

    // Programo el reinicio
    watchdog_reboot(0, 0, 5000); 
}


/**
 * @brief Inicio del manejo de la petición POST.
 * * Función de entrada cuando el servidor detecta envío de datos.
 * LA DEFINICION RESPETA LO DECLARADO EN LA DOC DE lwIP \lib\lwip\src\include\lwip\apps\httpd.h 
 */
err_t httpd_post_begin(void *connection, const char *uri, const char *http_request,
                 u16_t http_request_len, int content_len, char *response_uri,
                 u16_t response_uri_len, u8_t *post_auto_wnd)  {
  
  // Silencio las advertencias del compilador para los argumentos inutilizados.
  LWIP_UNUSED_ARG(connection);
  LWIP_UNUSED_ARG(http_request);
  LWIP_UNUSED_ARG(http_request_len);
  LWIP_UNUSED_ARG(content_len);
  LWIP_UNUSED_ARG(post_auto_wnd);

  // Reseteo flag de recepción
  server->post_recv=false;

  // Comparo la dirección de destino. Solo proceso el POST si "/wifi_conn.shtml".
  if (!memcmp(uri, "/wifi_conn.shtml", 17)) {

    // Solo permito continuar si la conexión es nueva o diferente a la que tengo registrada 
    // actualmente. Esto debido a que la la variable se vuelve a NULL finalizado el POST
    if (server->current_connection != connection) {
      
      // Registro esta conexión.
      server->current_connection = connection;
      
      // Pre-cargo una ruta por defecto (fallback) en caso de que el POST no se complete.
      snprintf(response_uri, response_uri_len, "/index.shtml");

      // Activo el manejo automático de la ventana de recepción TCP.
      *post_auto_wnd = 1;

      // Informo al servidor que la validación fue exitosa
      return ERR_OK;
    }
  }

  // Si la ruta no coincide o la conexión está bloqueada, rechazo el POST devolviendo un error.
  return ERR_VAL;
}

/**
 * @brief Recepción de datos del formulario POST.
 * * Función llamada por el servidor HTTP cada vez que llega un paquete TCP con datos del POST.
 * LA DEFINICION RESPETA LO DECLARADO EN LA DOC DE lwIP \lib\lwip\src\include\lwip\apps\httpd.h 
 * @param connection ID de la conexión TCP.
 * @param p Estructura de tipo pbuf (packet buffer) que contiene los datos recibidos.
 * @return err_t ERR_OK si los datos se procesan, ERR_VAL si hay error de contexto.
 */
err_t httpd_post_receive_data(void *connection, struct pbuf *p) {
  err_t ret;

  // Macro de lwIP para asegurar que el buffer recibido no sea nulo antes de operar.
  LWIP_ASSERT("NULL pbuf", p != NULL);

  // Verifico que los datos pertenezcan a la conexión que inició el POST.
  if (server->current_connection == connection) {
    
    // pbuf_memfind es una función de lwIP que busca cadenas de texto dentro de un pbuf, 
    // xq puede estar fragmentado en múltiples segmentos de memoria no contiguos.
    // Busco los tokens "ssid=" y "pass=" para identificar dónde comienzan los valores de cada campo en el cuerpo del mensaje POST.
    u16_t token_ssid = pbuf_memfind(p, "ssid=", 5, 0);
    u16_t token_pass = pbuf_memfind(p, "pass=", 5, 0);
 
    // Si ambos campos están presentes en el cuerpo del mensaje POST:
    if ((token_ssid != 0xFFFF) && (token_pass != 0xFFFF)) {
      
      // Calculo los offsets de inicio para los valores de cada campo (saltando el nombre del campo y el '=').
      u16_t value_ssid = token_ssid + 5;
      u16_t value_pass = token_pass + 5;
    
      u16_t len_ssid = 0;
      u16_t len_pass = 0;
      u16_t tmp;
      
      /* Cálculo de longitud para SSID: busco el delimitador '&' que separa los campos en el estándar HTTP */
      tmp = pbuf_memfind(p, "&", 1, value_ssid);
      if (tmp != 0xFFFF) {
        len_ssid = tmp - value_ssid;
      } else {
        // Si no hay '&', el valor llega hasta el final del pbuf.
        len_ssid = p->tot_len - value_ssid;
      }
      
      tmp = pbuf_memfind(p, "&", 1, value_pass);
      if (tmp != 0xFFFF) {
        len_pass = tmp - value_pass;
      } else {
        len_pass = p->tot_len - value_pass;
      }
      
      // Validación de seguridad para evitar overflow de búfer.
      if ((len_ssid > 0) && (len_ssid < WIFI_PASS_BUFSIZE) &&
          (len_pass > 0) && (len_pass < WIFI_PASS_BUFSIZE) ) {
        
        // pbuf_get_contiguous es provista por lwIP. Permite que si los datos están repartidos entre dos pbufs, 
        // los copia de forma lineal al buffer de destino. Si ya son contiguos, devuelve el puntero directo.
        char* tmpstr= (char*)pbuf_get_contiguous(p, &server->ssid, sizeof(server->ssid), len_ssid, value_ssid);
        tmpstr[len_ssid]=0; // Aseguro la terminación nula de la cadena.
        strcpy(server->ssid, tmpstr); // Almaceno el SSID en la estructura de control del servidor.

        
        tmpstr = (char*)pbuf_get_contiguous(p, &server->pass, sizeof(server->pass), len_pass, value_pass);
        tmpstr[len_pass]=0;
        strcpy(server->pass, tmpstr); // Almaceno el Password en la estructura de control del servidor.
        
        // Activo el flag para indicar en httpd_post_finished que la extracción de datos fue exitosa.
        server->post_recv=true;
      }
    }
     
    ret = ERR_OK;
  } else {
    // Si la conexión no coincide con la registrada, rechazo los datos.
    ret = ERR_VAL;
  }

  /* Esta función DEBE liberar siempre el pbuf recibido para evitar memory leaks. */
  pbuf_free(p);

  return ret;
}

/**
 * @brief Finalización de la petición POST.
 * * Función de cierre que se ejecuta tras recibir el último byte del cliente.
 * LA DEFINICION RESPETA LO DECLARADO EN LA DOC DE lwIP \lib\lwip\src\include\lwip\apps\httpd.h 
 * @param connection Identificador de la conexión actual.
 * @param response_uri Buffer para definir la página de respuesta tras el POST.
 * @param response_uri_len Longitud máxima del buffer de respuesta.
 */
void httpd_post_finished(void *connection, char *response_uri, u16_t response_uri_len) {
  
  // Verifico que la conexión que finaliza sea la que inició el proceso de configuración.
  if (server->current_connection == connection) {
    
    // Si el flag post_recv es true, garantizamos que los datos fueron extraídos con éxito.
    if (server->post_recv) {
        
        // Procedo a la escritura física en la memoria Flash.       
        save_to_flash();
        
        // Cargo la URL de éxito.
        snprintf(response_uri, response_uri_len, "/wifi_conn.shtml");
    } 
    
    // Libero el semáforo de conexión.
    server->current_connection = NULL;
  }
}
/*===== FIN MéTODO POST =====*/

/*  === Método SSI =====*/
// Definición de las etiquetas SSI (se guardan en RAM bajo la etiqueta httpd para garantizar baja latencia)
const char* __not_in_flash("httpd") ssi_tags[] = {
    "scanwifi",
    "ssid",
};

/**
 * @brief Manejador de etiquetas SSI (Server Side Inclusion).
 * * Función para inyectar contenido dinámico en las páginas HTML antes 
 * de que sean enviadas. Está marcada como __time_critical_func para 
 * ejecutarse desde SRAM. 
 * LA DEFINICION RESPETA LO DECLARADO EN LA DOC DE lwIP \lib\lwip\src\include\lwip\apps\httpd.h EN FORMATO MULTIPART
 * * @param iIndex Índice del tag encontrado (basado en el arreglo ssi_tags). 0 = scanwifi, 1 = ssid.
 * @param pcInsert Puntero al buffer donde escribo el contenido a inyectar.
 * @param iInsertLen Tamaño máximo permitido para la inyección.
 * @param current_tag_part Índice de la parte actual (para inserciones multiparte).
 * @param next_tag_part Puntero donde indico la siguiente parte a procesar.
 * @return Cantidad de caracteres efectivamente inyectados.
 */
u16_t __time_critical_func(ssi_handler)(int iIndex, char *pcInsert, int iInsertLen, u16_t current_tag_part, u16_t *next_tag_part)
{
    size_t printed;
    static char buff[500];
    char keyimg[]="<img src='img/key.png'>";
    char checked[8]="checked";
    int rssi=1;

    // Evalúo qué etiqueta detectó el servidor
    switch (iIndex) { 
        case 0: // Procesamiento para la etiqueta "scanwifi" en index.shtml
        if (aps) {
            // Verifico si todavía existen redes en mi lista aps por mostrar
            if (current_tag_part < aps->len) {
                // Según el RSSI de la red asigno el ícono de señal
                if (((aps->AP)+current_tag_part)->rssi > -90) rssi=2;
                if (((aps->AP)+current_tag_part)->rssi > -80) rssi=3;
                if (((aps->AP)+current_tag_part)->rssi > -70) rssi=4;

                // Si la red es abierta, elimino la imagen del candado
                if (((aps->AP)+current_tag_part)->auth_mode == CYW43_AUTH_OPEN) strcpy(keyimg,"");
                
                // Marco como seleccionado el primer elemento de la lista por defecto
                if (current_tag_part == 0) strcpy(checked, "checked"); else strcpy(checked, "");
                
                // Construyo la fila de la tabla HTML con los datos técnicos de la red detectada
                sprintf(buff, "<tr>"
                "<td>"
                "<input  type='radio' name='ssid' %s value='%s'>%s"
                "</td>"
                "<td>"
                "<img src='img/wifi%d.png'>"
                "</td>"
                "<td>%s</td></tr>", 
                checked, ((aps->AP)+current_tag_part)->ssid,((aps->AP)+current_tag_part)->ssid, rssi, keyimg);
                
                // Actualizo el puntero next_tag dado que si es diff de 0 indica al servidor
                // que la inserción de la etiqueta actual está incompleta y debe volver a llamar a esta función
                // utilizando dicho valor como el nuevo current_tag_part para procesar el siguiente fragmento de datos.
                *next_tag_part = current_tag_part + 1;
                
                // Imprimo el resultado final en el buffer de inserción del servidor
                printed = snprintf(pcInsert, iInsertLen, buff);

            } else {
                // Si llegué al final de la lista, devuelvo una cadena vacía
                printed = snprintf(pcInsert, iInsertLen, "");
            }
        }
        break;
        case 1: // Procesamiento para la etiqueta "ssid" en wifi_conn.shtml
            // Busco en mi estructura de servidor el nombre de la red elegida y lo inyecto para confirmar al usuario
            printed = snprintf(pcInsert, iInsertLen, server->ssid);
            break;
        default: 
          // En caso de índices desconocidos, no inyecto contenido
          printed = snprintf(pcInsert, iInsertLen, "");
    }
    
    // Devuelvo el total de bytes escritos para que el servidor ajuste el flujo del archivo
    return (u16_t)printed;
}
/*  === FIN MéTODO SSI =====*/

void ap_http_server_start() {
    // Resguardo memoria dinámica para escanear las redes WiFi disponibles.
    // La estrategia proviene del código de ejemplo de pico_w/wifi/wifi_scan
     aps = (SCAN_APS_T*) calloc(1, sizeof(SCAN_APS_T));
     if (!aps) {
        printf("No se pudo asignar memoria para escanear APs\n");
        return;
    }
    
    // Resguardo memoria dinámica para la estructura de contrl del POST.
    server = (HTTP_POST_SERVER_T*) calloc(1, sizeof(HTTP_POST_SERVER_T));
    if (!server) {
        printf("No se pudo asignar memoria para el servidor POST\n");        
        return;
    }
    
    // Inicialización del cyw43 (chip WiFi).
    if (cyw43_arch_init()) {
      printf("Error al inicializar el chip WiFi en el start del servidor HTTP\n");
      return;
    }
    
    // Habilito el modo AP (Access Point) con el SSID y la contraseña definidos.
    cyw43_arch_enable_ap_mode(WIFI_AP_SSID, WIFI_AP_PASSWORD, CYW43_AUTH_WPA2_AES_PSK);
    printf("Iniciando AP Mode: local IP:192.168.4.1\n");

    /* Server DHCP */
    // Sigo la estrategia del ejemplo pico_w/wifi/access_point
    ip_addr_t gw, mask;
    IP4_ADDR(ip_2_ip4(&gw), 192, 168, 4, 1);      // Dirección IP del gateway (la picoW)
    IP4_ADDR(ip_2_ip4(&mask), 255, 255, 255, 0);  // Máscara de subred
    dhcp_server_init(&dhcp_server, &gw, &mask);   // Función propia de la SDK para iniciar el servidor DHCP

    // Start the dns server
    dns_server_init(&dns_server, &cyw43_state.netif[CYW43_ITF_AP].ip_addr);

    // Escaneo inicial de las redes WiFi disponibles.
    scan_aps(aps, 2000);
  
    //check tag length
    u16_t i;
    for (i = 0; i < LWIP_ARRAYSIZE(ssi_tags); i++) {
        LWIP_ASSERT("Tag demasiado largo para LWIP_HTTPD_MAX_TAG_NAME_LEN",
                    strlen(ssi_tags[i]) <= LWIP_HTTPD_MAX_TAG_NAME_LEN);
    }
    
    http_set_ssi_handler(ssi_handler, ssi_tags, LWIP_ARRAYSIZE(ssi_tags));
    http_set_cgi_handlers(cgi_handlers, LWIP_ARRAYSIZE(cgi_handlers));

    httpd_init();
 
}

void ap_http_server_stop() {
    dhcp_server_deinit(&dhcp_server);
    dns_server_deinit(&dns_server);
    free(aps);
    cyw43_arch_deinit();
}