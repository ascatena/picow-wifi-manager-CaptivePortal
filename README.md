# Proyecto: Pico W WiFi Manager (Portal Cautivo)

![Platform](https://img.shields.io/badge/Platform-Raspberry%20Pi%20Pico%20W-c51a4a?logo=raspberrypi&logoColor=white)
![Language](https://img.shields.io/badge/Language-C%2FC%2B%2B-00599C?logo=c&logoColor=white)
![Stack](https://img.shields.io/badge/Network%20Stack-lwIP-lightgrey)
![IDE](https://img.shields.io/badge/IDE-VS%20Code-007ACC?logo=visualstudiocode&logoColor=white)

## 1. Función General
Este proyecto constituye la infraestructura de conectividad y aprovisionamiento de red para el sistema WIMUMO. Su objetivo primordial es resolver la dependencia del código fuente para la configuración de redes: permite que cualquier usuario final vincule el dispositivo a una red WiFi local mediante una interfaz web intuitiva, eliminando la necesidad de reprogramar el microcontrolador ante cambios de entorno. Para ello, implementa un **Portal Cautivo** que se activa automáticamente cuando el dispositivo requiere atención del usuario para establecer el enlace inalámbrico.

## 2. Lógica de Funcionamiento
El firmware opera siguiendo un flujo de estados definido:

1.  **Chequeo de Persistencia**: Al iniciar, el sistema consulta un sector específico de la memoria Flash (emulando una EEPROM) buscando un objeto JSON con el SSID y el Password guardados.
2.  **Intento de Enlace (Modo Station)**: Si existen credenciales, la función `connect_to_wifi_ssid()` intenta establecer la conexión con un timeout de 20 segundos.
3.  **Fallback a Modo Access Point (AP)**: Si la Flash está vacía o el router no responde, el chip CYW43 conmuta a modo AP, creando la red `WIMUMO_AP`. 
4.  **Activación de Servicios**: En modo AP, se inician simultáneamente los servidores HTTP, DHCP (para asignar IPs dinámicas a los clientes) y DNS (para el control de tráfico).
5. **Web Portal Cautivo**: Se levanta una página web en la dirección IP de la RPi Pico W, a la cual se redirigirá cualquier consulta que llegue al servidor, funcionando como un Portal Cautivo. En esta Web al usuario se le permite visualizar la redes WiFi disponibles, realizar una actualización de las mismas, e ingresar finalmente las credenciales de una de ellas.
6.  **Reinicio por Watchdog**: Tras recibir y guardar los nuevos datos, el sistema utiliza el Watchdog para realizar un reinicio limpio y aplicar la configuración.

## 3. Tecnologías Implementadas (SSI, CGI y makefsdata)

### A. makefsdata: El Sistema de Archivos Embebido

La RPi Pico W no expone un sistema de archivos accesible en tiempo de ejecución. Para servir los recursos web (HTML, CSS, imágenes PNG) desde el servidor lwIP, se utiliza `makefsdata`, una herramienta de host que se ejecuta durante el proceso de compilación, no en el microcontrolador.

**Mecanismo de operación:** `makefsdata` recorre recursivamente la carpeta `/fs` del proyecto mediante la librería `tinydir.h` y convierte cada archivo en un arreglo estático de bytes hexadecimales en C. Cada entrada del arreglo incluye, además del contenido del archivo, la cabecera HTTP preformateada (status line, `Content-Type`, etc.), de modo que lwIP puede transmitir el recurso directamente al cliente TCP sin ningún procesamiento en tiempo de ejecución. El resultado de esta transformación es el archivo `_fsdata.c`, cuya ruta se declara en `lwipopts.h` con la directiva:

```c
#define HTTPD_FSDATA_FILE "_fsdata.c"
```

**Implicancia de diseño:** al estar compilado en la imagen de firmware, el sistema de archivos es completamente de solo lectura y estático. Cualquier modificación a los recursos web (HTML, CSS, imágenes) requiere reejecutar `makefsdata` y recompilar el firmware. Esta restricción es deliberada y es la razón por la que se implementan SSI y CGI: para introducir dinamismo sin alterar los archivos base.

---

### B. SSI (Server Side Includes)

SSI es el mecanismo mediante el cual lwIP inyecta contenido generado en tiempo de ejecución dentro de los archivos `.shtml` almacenados en `_fsdata.c`, justo antes de enviarlos al navegador.

**Configuración:** SSI se habilita en `lwipopts.h` con `LWIP_HTTPD_SSI 1`. La directiva `LWIP_HTTPD_SSI_INCLUDE_TAG 0` desactiva el prefijo `<!--#` del estándar, de modo que las etiquetas se escriben directamente como `<!--scanwifi-->` y `<!--ssid-->` en los archivos `.shtml`.

**Etiquetas definidas en este proyecto** (arreglo `ssi_tags[]` en `ap_http_server.c`):

| Tag | Archivo | Contenido inyectado |
|---|---|---|
| `scanwifi` | `index.shtml` | Filas `<tr>` HTML completas por cada red detectada, incluyendo SSID, ícono de señal según RSSI y candado si la red no es abierta. |
| `ssid` | `wifi_conn.shtml` | Nombre de la red seleccionada por el usuario, para confirmar la elección antes del reinicio. |

**Funcionamiento del handler multiparte:** dado que `iInsertLen` (el buffer disponible por llamada) puede ser menor que el HTML total a inyectar, se habilita `LWIP_HTTPD_SSI_MULTIPART 1`. El handler `ssi_handler()` utiliza el parámetro `current_tag_part` como índice sobre el arreglo `aps->AP[]`: en cada invocación genera la fila HTML de una red y escribe `*next_tag_part = current_tag_part + 1` para indicarle a lwIP que debe volver a llamar al handler. El ciclo termina cuando `current_tag_part >= aps->len`, momento en que se inyecta una cadena vacía. Esta función está marcada con `__time_critical_func` para ejecutarse desde SRAM, evitando latencias de acceso a Flash durante la transmisión HTTP.

---

### C. CGI (Common Gateway Interface)

CGI vincula URLs específicas con funciones C que se ejecutan en el microcontrolador. En este proyecto cumple dos roles diferenciados: disparar acciones de hardware y resolver el mecanismo del portal cautivo.

**Configuración:** se habilita con `LWIP_HTTPD_CGI 1` en `lwipopts.h`. El registro de handlers se realiza mediante `http_set_cgi_handlers()` en `ap_http_server_start()`, pasándole la tabla estática `cgi_handlers[]`.

**Tabla de endpoints CGI registrados:**

| URL | Handler | Acción |
|---|---|---|
| `/wifi_refresh.cgi` | `cgi_handler_wifi_refresh` | Llama a `scan_aps()` para actualizar la lista de redes y redirige a `index.shtml`. |
| `/generate_204`, `/gen_204` | `cgi_handler_captive_portal` | Detección de portal Android/Chrome: redirige a `index.shtml`. |
| `/hotspot-detect.html`, `/canonical.html`, `/success.html` | `cgi_handler_captive_portal` | Detección de portal iOS/macOS: redirige a `index.shtml`. |
| `/ncsi.txt`, `/connecttest.txt`, `/redirect`, `/success.txt` | `cgi_handler_captive_portal` | Detección de portal Windows: redirige a `index.shtml`. |

**Separación de responsabilidades con POST:** CGI maneja exclusivamente peticiones GET que disparan acciones o redireccionamientos. El envío de credenciales (SSID y contraseña) utiliza el mecanismo POST de lwIP (`httpd_post_begin` / `httpd_post_receive_data` / `httpd_post_finished`), documentado en la Sección 4, ya que requiere el manejo de buffers TCP fragmentados (`pbuf`) que CGI no gestiona.

## 4. Gestión de Datos y Mensajes HTTP

### A. Protocolo POST y manejo de pbufs fragmentados

El envío de credenciales desde el formulario web utiliza HTTP POST hacia el endpoint `/wifi_conn.shtml`. lwIP gestiona este flujo mediante tres callbacks con firmas fijas definidas en `lwip/apps/httpd.h`, que el proyecto implementa en `ap_http_server.c`:

**`httpd_post_begin()`** es invocado al detectar la cabecera POST. Aquí se valida que la URI de destino sea exactamente `/wifi_conn.shtml` y que la conexión entrante sea diferente a la que ya esté en curso (control de concurrencia mediante `server->current_connection`). Si la validación pasa, se pre-carga `/index.shtml` como URI de fallback en `response_uri` por si el proceso falla, y se habilita el control automático de ventana TCP con `*post_auto_wnd = 1`.

**`httpd_post_receive_data()`** es llamado cada vez que llega un segmento TCP con datos del body. Dado que el body puede estar repartido en múltiples `pbuf` no contiguos en memoria, no es válido acceder al payload con aritmética de punteros directa. El proyecto resuelve esto con dos funciones de lwIP: `pbuf_memfind()` para localizar los tokens `ssid=` y `pass=` dentro de la cadena fragmentada, y `pbuf_get_contiguous()` para copiar el valor de cada campo a un buffer lineal de forma segura, incluso si el valor está partido entre dos segmentos. Una vez extraídos ambos campos, se activa el flag `server->post_recv = true`. El pbuf **debe** liberarse con `pbuf_free(p)` al final de esta función para evitar memory leaks en el heap de lwIP.

**`httpd_post_finished()`** es el cierre del ciclo: si `post_recv` es `true`, invoca `save_to_flash()` y redirige al usuario a `/wifi_conn.shtml` como confirmación. Si el flag está en `false` (datos incompletos o conexión errónea), la redirección cae al fallback `/index.shtml` definido en `httpd_post_begin()`.

### B. Decodificación de URL (`urldecode()`)

Los navegadores codifican el body de un formulario en formato `application/x-www-form-urlencoded`: los caracteres especiales se reemplazan por su valor hexadecimal precedido de `%` (ej. `!` → `%21`, `@` → `%40`), y los espacios se representan como `+`. Si las credenciales se almacenaran en Flash sin decodificar, la contraseña que intente usar `cyw43_arch_wifi_connect_timeout_ms()` sería diferente a la que el usuario tipeó, haciendo imposible la conexión.

`urldecode()` resuelve esto en un único pasaje sobre la cadena: detecta secuencias `%XX`, construye la representación `0x<XX>` y convierte el valor con `strtol()`, reemplaza `+` por espacio, y copia el resto de caracteres sin modificación. La función opera **in-place** sobre el mismo buffer de entrada, por lo que no requiere memoria adicional. Es invocada sobre `server->ssid` y `server->pass` en `save_to_flash()`, inmediatamente antes de formatear el JSON, garantizando que lo que se escribe en Flash es el texto plano original.

### C. Serialización con cJSON y escritura en Flash

Las credenciales no se almacenan como dos cadenas concatenadas sino como un objeto JSON serializado:

```json
{"ssid":"NombreRed","pass":"Contraseña"}
```

Esto se construye en `save_to_flash()` mediante `sprintf()` directo sobre un buffer de 256 bytes (sin usar la API de construcción de cJSON en la escritura), y se parsea en `connect_to_wifi_ssid()` con `cJSON_Parse()` y `cJSON_GetObjectItem()`. La elección de JSON como formato de persistencia tiene una implicancia de diseño concreta: agregar campos futuros (como modo de seguridad, IP estática, o servidor NTP) no requiere cambiar el layout binario del sector de Flash ni versionar el parser, ya que cJSON ignora campos desconocidos al leer.

La escritura física en Flash es la operación más crítica del firmware: ejecutarla con interrupciones activas causa corrupción de datos o un hard fault, dado que la Flash no puede ser leída (XIP) mientras se está borrando o programando. Por este motivo `save_to_flash()` está marcada con `__time_critical_func` (se copia a SRAM antes de ejecutarse) y envuelve las operaciones `flash_range_erase()` y `flash_range_program()` entre `save_and_disable_interrupts()` y `restore_interrupts()`. Tras la escritura exitosa, se programa un reinicio mediante `watchdog_reboot(0, 0, 5000)` con un delay de 5 segundos para que la respuesta HTTP llegue al navegador antes de que el dispositivo se reinicie.

## 5. Diagrama de Flujo y Lógica de Estados
El funcionamiento del sistema se rige por un flujo de eventos que prioriza la recuperación de la conexión antes de habilitar los servicios de configuración. El siguiente diagrama ilustra la toma de decisiones del firmware.
![Diagrama de Flujo](img/diagrama_de_flujo.png)

* **Inicio**: El sistema arranca y entra en una ventana de espera de 5 segundos.
* **Detección de Reset**: Se realiza un polling del botón físico (GPIO 7). Si se detecta una presión prolongada (2s), se ejecutan las funciones de borrado de la memoria Flash.
* **Validación de Credenciales**: El sistema verifica la existencia de un objeto JSON válido en la memoria Flash.
* **Bifurcación de Modo**: 
    * **Si existen datos**: Intenta la conexión en modo **Station (STA)**.
    * **Si no existen o falla**: Conmuta automáticamente a **Modo Access Point (AP)**, levantando la infraestructura de Portal Cautivo.

## 6. Referencia de Funciones Críticas

| Función | Ubicación | Problema que resuelve / Propósito |
| :--- | :--- | :--- |
| `connect_to_wifi_ssid()` | `picow_wifimanager.c` | Motor de conexión: recupera el JSON de la flash y gestiona el enlace al router. |
| `ap_http_server_start()` | `ap_http_server.c` | Punto de entrada del modo AP: inicializa el chip WiFi, levanta los servidores DHCP y DNS, registra los handlers SSI y CGI, y dispara el primer escaneo de redes. Es invocada por `main()` cuando falla o no existe conexión STA. |
| `ssi_handler()` | `ap_http_server.c` | Inyecta dinámicamente el HTML para mostrar redes, niveles de señal y seguridad. |
| `httpd_post_begin()` | `ap_http_server.c` | Primer callback del ciclo POST: valida la URI de destino, controla concurrencia de conexiones y establece la URI de fallback en caso de fallo posterior. |
| `httpd_post_receive_data()` | `ap_http_server.c` | Segundo callback del ciclo POST: extrae SSID y Password del paquete TCP mediante `pbuf_memfind()` y `pbuf_get_contiguous()`, manejando buffers fragmentados. |
| `httpd_post_finished()` | `ap_http_server.c` | Cierre del ciclo POST: si los datos fueron extraídos correctamente, invoca `save_to_flash()` y redirige a la página de confirmación; de lo contrario aplica el fallback a `index.shtml`. |
| `save_to_flash()` | `ap_http_server.c` | Persistencia: deshabilita interrupciones para realizar un borrado/escritura seguro en la Flash. |
| `scan_aps()` | `wifi_scan.c` | Orquesta el escaneo asincrónico del chip WiFi: inicia el proceso, ejecuta el loop de polling y reporta los resultados al finalizar. |
| `scan_result()` | `wifi_scan.c` | Callback invocado por el SDK por cada red detectada. Implementa la deduplicación por SSID, retiene la entrada de mayor RSSI ante duplicados, y gestiona el `realloc()` dinámico del arreglo de resultados en heap. |
| `dns_server_process()` | `dnsserver.c` | Captive Portal Hijacking: responde a cualquier consulta DNS con la IP local para forzar la apertura del portal. |
| `urldecode()` | `ap_http_server.c` | Resuelve la conversión de caracteres codificados en HTTP a texto plano para el microcontrolador. |

## 7. Mapeo de Hardware
| Periférico | Pin Pico W | Función |
| :--- | :--- | :--- |
| **Switch** | GPIO 7 | Reset de credenciales (mantener presionado 2s al inicio). |
| **LED Status** | CYW43_LED | Parpadeo: Modo AP activo. Encendido fijo: Conectado a WiFi. |

## 8. Build y Upload (VS Code)

### Prerequisitos

- [Visual Studio Code](https://code.visualstudio.com/) con la extensión **Raspberry Pi Pico** instalada.
- El workspace del proyecto debe abrirse a través del SDK de la Pico (`Open with Pico SDK` o desde el entorno configurado por la extensión), lo que habilita la barra de tareas inferior con los accesos directos de compilación y upload.

> ⚠️ **Nota sobre `makefsdata`:** si se modifican archivos dentro de la carpeta `/fs` (HTML, CSS, imágenes), es obligatorio regenerar `_fsdata.c` ejecutando `makefsdata` sobre esa carpeta **antes** de compilar. De lo contrario, los cambios en la interfaz web no se reflejarán en el firmware.

---

### Compilar

Desde la **barra de tareas inferior** del workspace SDK, hacer clic en el botón **`Compile`**. Esto ejecuta internamente `cmake --build` sobre el directorio `build/` y genera todos los artefactos. Alternativamente, se puede usar la paleta de comandos (`Ctrl+Shift+P`) y ejecutar `CMake: Build`.

El archivo de salida que se utilizará para flashear es:

```
build/<nombre_proyecto>.uf2
```

---

### Subir a la Pico W (Upload)

**Método 1 — Barra de tareas (recomendado):**
Con la Pico W conectada en modo BOOTSEL (ver más abajo), hacer clic en el botón **`Run`** en la barra de tareas inferior del workspace SDK. La extensión copia automáticamente el `.uf2` al dispositivo y este reinicia con el nuevo firmware.

**Método 2 — Manual:**
1. Mantener presionado el botón **BOOTSEL** de la Pico W mientras se conecta el cable USB.
2. El dispositivo aparecerá como una unidad de almacenamiento USB llamada `RPI-RP2`.
3. Copiar el archivo `build/<nombre_proyecto>.uf2` a esa unidad. La Pico se reinicia automáticamente al completar la copia.