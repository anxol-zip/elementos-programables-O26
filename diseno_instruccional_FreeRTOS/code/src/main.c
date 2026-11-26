// Practica integradora - Elementos Programables
// Sistema de monitoreo multitarea con FreeRTOS: Scheduling, Mutex y semaforo binario
// Equipo Chapatas, grupo B:
//   Angel Rugerio Jiménez #201720
//   Axel García Arellano #201251
//   Yohualli Ollin Luna Reyes #189670
//   Diego Navarro Sánchez #202497
// 22/11/26

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

// ---------------------------------------------------------------------------
// Hardware
// ---------------------------------------------------------------------------

// Pico W / Pico 2 W: el LED integrado esta en el chip inalambrico (CYW43),
// no en un GPIO, asi que se usa un LED externo en GP15 (330 ohm a GND)
#ifdef CYW43_WL_GPIO_LED_PIN
#define LED_PIN 15
#else
#define LED_PIN 25
#endif

// Boton entre GPIO13 y GND, con pull-up interno: suelto = 1, presionado = 0.
// Se usa pull-up y no pull-down por la errata RP2350-E9 (ver README).
#define BUTTON_PIN 13
#define DEBOUNCE_MS 50u

// Prioridad de la IRQ de GPIO. En el RP2350 una ISR que llama funciones
// ...FromISR() debe tener prioridad numericamente >= configMAX_SYSCALL_INTERRUPT_PRIORITY.
#define BUTTON_IRQ_PRIORITY PICO_DEFAULT_IRQ_PRIORITY

// ---------------------------------------------------------------------------
// Parametros del experimento del Mutex (Parte B)
// ---------------------------------------------------------------------------

// 1 = el puerto serial se protege con el Mutex (funcionamiento normal)
// 0 = sin Mutex, para observar la condicion de carrera
#define USAR_MUTEX 1

// Pausa entre las lineas del reporte de Task 4. En 0 para el funcionamiento
// normal; con 300 ms el reporte dura 1.2 s y le caen encima las activaciones
// de Task 1 (a los 500 ms) y de Task 1 y Task 2 (a los 1000 ms), asi que la
// mezcla se vuelve visible. Con 100 ms termina antes y nunca se mezcla.
#define PAUSA_ENTRE_LINEAS_MS 0

// ---------------------------------------------------------------------------
// Tareas: prioridad, periodo y pila
// ---------------------------------------------------------------------------

#define PRIO_INDICADOR   1
#define PRIO_MONITOREO   2
#define PRIO_EVENTOS     3
#define PRIO_DIAGNOSTICO 1

#define PERIODO_INDICADOR_MS   500
#define PERIODO_MONITOREO_MS   1000
#define PERIODO_DIAGNOSTICO_MS 3000

#define PILA_TAREA 512   // en palabras: 512 * 4 = 2 KB por tarea

// ---------------------------------------------------------------------------
// Objetos de FreeRTOS
// ---------------------------------------------------------------------------

static SemaphoreHandle_t mutex_serial;   // Parte B: protege el puerto USB CDC
static SemaphoreHandle_t mutex_datos;    // protege las variables de los sensores
static SemaphoreHandle_t sem_evento;     // Parte C: semaforo binario del boton

static TaskHandle_t tarea_indicador_h;
static TaskHandle_t tarea_monitoreo_h;
static TaskHandle_t tarea_eventos_h;
static TaskHandle_t tarea_diagnostico_h;

// ---------------------------------------------------------------------------
// Datos compartidos
// ---------------------------------------------------------------------------

// Variables simuladas del vehiculo. Las escribe Task 2 y las lee Task 4.
typedef struct {
    uint32_t muestra;
    int velocidad_kmh;
    int rpm;
    int temp_motor_c;
    int bateria_mv;
} sensores_t;

static sensores_t sensores = {0, 0, 800, 20, 12600};

// Variables que usa la interrupcion del boton
static volatile TickType_t ultimo_flanco_tick = 0;
static volatile TickType_t tick_evento = 0;
static volatile uint32_t eventos_boton = 0;      // pulsaciones validas (ISR)
static volatile uint32_t eventos_perdidos = 0;   // semaforo ya estaba en 1
static volatile uint32_t eventos_atendidos = 0;  // atendidos por Task 3

// ---------------------------------------------------------------------------
// Acceso al puerto serial
// ---------------------------------------------------------------------------

static void serial_tomar(void) {
#if USAR_MUTEX
    xSemaphoreTake(mutex_serial, portMAX_DELAY);
#endif
}

static void serial_liberar(void) {
#if USAR_MUTEX
    xSemaphoreGive(mutex_serial);
#endif
}

static const char *nombre_estado(eTaskState estado) {
    switch (estado) {
        case eRunning:   return "Running";
        case eReady:     return "Ready";
        case eBlocked:   return "Blocked";
        case eSuspended: return "Suspended";
        case eDeleted:   return "Deleted";
        default:         return "Invalid";
    }
}

// ---------------------------------------------------------------------------
// Interrupcion del boton (Parte C)
// ---------------------------------------------------------------------------

// No imprime nada: solo valida la pulsacion y da el semaforo.
// El trabajo se hace en Task 3.
// Antirrebote: la interrupcion llega en los dos flancos y una bajada solo
// cuenta si la linea llevaba DEBOUNCE_MS sin cambiar. Asi tampoco cuentan
// los rebotes al soltar el boton.
static void button_isr(uint gpio, uint32_t events) {
    if (gpio != BUTTON_PIN) return;

    TickType_t ahora = xTaskGetTickCountFromISR();
    bool estable = (ahora - ultimo_flanco_tick) >= pdMS_TO_TICKS(DEBOUNCE_MS);
    ultimo_flanco_tick = ahora;
    if (!(events & GPIO_IRQ_EDGE_FALL) || !estable) return;

    eventos_boton++;
    tick_evento = ahora;

    BaseType_t despertar_tarea = pdFALSE;
    if (xSemaphoreGiveFromISR(sem_evento, &despertar_tarea) != pdPASS) {
        // El semaforo binario ya estaba en 1: Task 3 no alcanzo a tomarlo
        eventos_perdidos++;
    }
    // Si Task 3 tiene mas prioridad que la tarea interrumpida, cambia de
    // contexto al salir de la ISR en vez de esperar al siguiente tick
    portYIELD_FROM_ISR(despertar_tarea);
}

// ---------------------------------------------------------------------------
// Task 1 - Indicador: parpadeo del LED
// ---------------------------------------------------------------------------

static void tarea_indicador(void *pvParameters) {
    (void)pvParameters;
    TickType_t ultimo_despertar = xTaskGetTickCount();
    bool led = false;

    while (true) {
        led = !led;
        gpio_put(LED_PIN, led);

        serial_tomar();
        printf("[Task 1: LED %s] tick = %lu\n", led ? "on" : "off",
               (unsigned long)xTaskGetTickCount());
        serial_liberar();

        xTaskDelayUntil(&ultimo_despertar, pdMS_TO_TICKS(PERIODO_INDICADOR_MS));
    }
}

// ---------------------------------------------------------------------------
// Task 2 - Monitoreo: actualiza las variables simuladas
// ---------------------------------------------------------------------------

static void tarea_monitoreo(void *pvParameters) {
    (void)pvParameters;
    TickType_t ultimo_despertar = xTaskGetTickCount();
    int paso_velocidad = 10;   // la velocidad sube y baja entre 0 y 120 km/h
    sensores_t copia;

    while (true) {
        // Seccion critica de los datos: solo actualizar y copiar
        xSemaphoreTake(mutex_datos, portMAX_DELAY);
        sensores.muestra++;
        sensores.velocidad_kmh += paso_velocidad;
        if (sensores.velocidad_kmh >= 120 || sensores.velocidad_kmh <= 0) {
            paso_velocidad = -paso_velocidad;
        }
        sensores.rpm = 800 + sensores.velocidad_kmh * 30;
        if (sensores.temp_motor_c < 90) sensores.temp_motor_c += 2;
        sensores.bateria_mv = 12600 - (int)(sensores.muestra % 5) * 20;
        copia = sensores;
        xSemaphoreGive(mutex_datos);

        // Se imprime la copia, con el mutex de datos ya liberado
        serial_tomar();
        printf("[Task 2: Monitoreo] muestra %lu | %3d km/h | %4d rpm | %2d C | %d.%02d V\n",
               (unsigned long)copia.muestra, copia.velocidad_kmh, copia.rpm,
               copia.temp_motor_c, copia.bateria_mv / 1000, (copia.bateria_mv % 1000) / 10);
        serial_liberar();

        xTaskDelayUntil(&ultimo_despertar, pdMS_TO_TICKS(PERIODO_MONITOREO_MS));
    }
}

// ---------------------------------------------------------------------------
// Task 3 - Eventos: espera el semaforo del boton
// ---------------------------------------------------------------------------

static void tarea_eventos(void *pvParameters) {
    (void)pvParameters;

    // La tarea configura su propia fuente de eventos: la interrupcion se
    // habilita hasta que el semaforo existe y el scheduler ya corre
    irq_set_priority(IO_IRQ_BANK0, BUTTON_IRQ_PRIORITY);
    gpio_set_irq_enabled_with_callback(BUTTON_PIN, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE,
                                       true, &button_isr);

    while (true) {
        // Bloqueada (sin consumir CPU) hasta que la ISR de el semaforo
        xSemaphoreTake(sem_evento, portMAX_DELAY);

        TickType_t atendido = xTaskGetTickCount();
        TickType_t presionado = tick_evento;
        eventos_atendidos++;

        serial_tomar();
        printf("[Task 3: Evento] boton #%lu atendido | presionado en tick %lu, "
               "atendido en tick %lu (latencia %lu ms)\n",
               (unsigned long)eventos_atendidos, (unsigned long)presionado,
               (unsigned long)atendido,
               (unsigned long)((atendido - presionado) * portTICK_PERIOD_MS));
        serial_liberar();
    }
}

// ---------------------------------------------------------------------------
// Task 4 - Diagnostico: reporte de estado de varias lineas
// ---------------------------------------------------------------------------

static void pausa_entre_lineas(void) {
#if PAUSA_ENTRE_LINEAS_MS > 0
    vTaskDelay(pdMS_TO_TICKS(PAUSA_ENTRE_LINEAS_MS));
#endif
}

static void tarea_diagnostico(void *pvParameters) {
    (void)pvParameters;
    TickType_t ultimo_despertar = xTaskGetTickCount();
    sensores_t copia;

    while (true) {
        // Primero se juntan los datos, fuera de la seccion critica del serial
        xSemaphoreTake(mutex_datos, portMAX_DELAY);
        copia = sensores;
        xSemaphoreGive(mutex_datos);

        uint32_t boton = eventos_boton;
        uint32_t atendidos = eventos_atendidos;
        uint32_t perdidos = eventos_perdidos;
        eTaskState estado_t3 = eTaskGetState(tarea_eventos_h);
        size_t heap_libre = xPortGetFreeHeapSize();
        UBaseType_t pila_t1 = uxTaskGetStackHighWaterMark(tarea_indicador_h);
        UBaseType_t pila_t2 = uxTaskGetStackHighWaterMark(tarea_monitoreo_h);
        UBaseType_t pila_t3 = uxTaskGetStackHighWaterMark(tarea_eventos_h);
        UBaseType_t pila_t4 = uxTaskGetStackHighWaterMark(NULL);

        // Seccion critica: el reporte completo sale sin mensajes intercalados
        serial_tomar();
        printf("[Task 4: Diagnostico] ======== tick %lu ========\n",
               (unsigned long)xTaskGetTickCount());
        pausa_entre_lineas();
        printf("[Task 4: Diagnostico] sensores: muestra %lu, %d km/h, %d rpm, %d C\n",
               (unsigned long)copia.muestra, copia.velocidad_kmh, copia.rpm, copia.temp_motor_c);
        pausa_entre_lineas();
        printf("[Task 4: Diagnostico] eventos: boton %lu, atendidos %lu, perdidos %lu | Task 3: %s\n",
               (unsigned long)boton, (unsigned long)atendidos, (unsigned long)perdidos,
               nombre_estado(estado_t3));
        pausa_entre_lineas();
        printf("[Task 4: Diagnostico] heap libre %u B | pila libre min (palabras) T1 %lu, T2 %lu, T3 %lu, T4 %lu\n",
               (unsigned)heap_libre, (unsigned long)pila_t1, (unsigned long)pila_t2,
               (unsigned long)pila_t3, (unsigned long)pila_t4);
        pausa_entre_lineas();
        printf("[Task 4: Diagnostico] ======== fin ========\n");
        serial_liberar();

        xTaskDelayUntil(&ultimo_despertar, pdMS_TO_TICKS(PERIODO_DIAGNOSTICO_MS));
    }
}

// ---------------------------------------------------------------------------
// Desborde de pila
// ---------------------------------------------------------------------------

// Con configCHECK_FOR_STACK_OVERFLOW = 2, el kernel revisa en cada cambio de
// contexto que la tarea que sale no se haya pasado de su pila y, si se paso,
// llama a esta funcion. No imprime nada porque la memoria ya puede estar
// corrupta: detiene todo y deja el LED encendido fijo como senal de falla.
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName) {
    (void)xTask;
    (void)pcTaskName;
    taskDISABLE_INTERRUPTS();
    gpio_put(LED_PIN, 1);
    while (true) { tight_loop_contents(); }
}

// ---------------------------------------------------------------------------
// Arranque
// ---------------------------------------------------------------------------

// Antes de vTaskStartScheduler(), FreeRTOS deja enmascaradas las
// interrupciones desde que se usa el kernel por primera vez (el SDK ya lo usa
// antes de main). Sin interrupciones el USB no se puede conectar, asi que
// esperar el monitor serial dentro de main() no sirve: el encabezado se
// imprimia sin nadie escuchando. Por eso la espera, el encabezado y la
// creacion de objetos y tareas se hacen en esta tarea, ya con el scheduler
// corriendo. Tiene la prioridad mas alta, asi que las cuatro tareas que crea
// no corren hasta que ella termina y se borra.
#define PRIO_ARRANQUE    (configMAX_PRIORITIES - 1)
#define ESPERA_SERIAL_MS 10000

static void tarea_arranque(void *param) {
    (void)param;

    // Espera hasta 10 s a que se abra el monitor serial
    for (int i = 0; i < ESPERA_SERIAL_MS / 100 && !stdio_usb_connected(); i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    printf("\n=== Monitoreo multitarea con FreeRTOS %s ===\n", tskKERNEL_VERSION_NUMBER);
    printf("Tick rate: %u Hz | prioridades 0..%u | LED GP%d | boton GP%d\n",
           (unsigned)configTICK_RATE_HZ, (unsigned)(configMAX_PRIORITIES - 1), LED_PIN, BUTTON_PIN);
    printf("Mutex del serial: %s | pausa entre lineas de Task 4: %d ms\n\n",
           USAR_MUTEX ? "activo" : "DESACTIVADO", PAUSA_ENTRE_LINEAS_MS);

    // Mutex y semaforo antes que las tareas que los usan.
    // xSemaphoreCreateBinary() lo crea vacio (en 0): Task 3 se bloquea
    // hasta el primer evento.
    mutex_serial = xSemaphoreCreateMutex();
    mutex_datos = xSemaphoreCreateMutex();
    sem_evento = xSemaphoreCreateBinary();
    printf("Mutex serial:     %s\n", mutex_serial != NULL ? "OK" : "ERROR");
    printf("Mutex datos:      %s\n", mutex_datos != NULL ? "OK" : "ERROR");
    printf("Semaforo binario: %s\n", sem_evento != NULL ? "OK" : "ERROR");

    BaseType_t ok1 = xTaskCreate(tarea_indicador, "Indicador", PILA_TAREA, NULL,
                                 PRIO_INDICADOR, &tarea_indicador_h);
    BaseType_t ok2 = xTaskCreate(tarea_monitoreo, "Monitoreo", PILA_TAREA, NULL,
                                 PRIO_MONITOREO, &tarea_monitoreo_h);
    BaseType_t ok3 = xTaskCreate(tarea_eventos, "Eventos", PILA_TAREA, NULL,
                                 PRIO_EVENTOS, &tarea_eventos_h);
    BaseType_t ok4 = xTaskCreate(tarea_diagnostico, "Diagnostico", PILA_TAREA, NULL,
                                 PRIO_DIAGNOSTICO, &tarea_diagnostico_h);

    printf("Task 1 Indicador   (prio %d, %4d ms): %s\n", PRIO_INDICADOR, PERIODO_INDICADOR_MS,
           ok1 == pdPASS ? "OK" : "ERROR");
    printf("Task 2 Monitoreo   (prio %d, %4d ms): %s\n", PRIO_MONITOREO, PERIODO_MONITOREO_MS,
           ok2 == pdPASS ? "OK" : "ERROR");
    printf("Task 3 Eventos     (prio %d, boton):   %s\n", PRIO_EVENTOS,
           ok3 == pdPASS ? "OK" : "ERROR");
    printf("Task 4 Diagnostico (prio %d, %4d ms): %s\n", PRIO_DIAGNOSTICO, PERIODO_DIAGNOSTICO_MS,
           ok4 == pdPASS ? "OK" : "ERROR");

    if (mutex_serial == NULL || mutex_datos == NULL || sem_evento == NULL ||
        ok1 != pdPASS || ok2 != pdPASS || ok3 != pdPASS || ok4 != pdPASS) {
        printf("ERROR: no hay heap suficiente (configTOTAL_HEAP_SIZE).\n");
        vTaskSuspendAll();   // detiene todo: el sistema quedo incompleto
        while (true) { tight_loop_contents(); }
    }

    printf("Iniciando tareas...\n\n");
    vTaskDelete(NULL);   // al borrarse, el scheduler pasa a las cuatro tareas
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

int main(void) {
    stdio_init_all();

    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);
    gpio_put(LED_PIN, 0);

    gpio_init(BUTTON_PIN);
    gpio_set_dir(BUTTON_PIN, GPIO_IN);
    gpio_pull_up(BUTTON_PIN);

    if (xTaskCreate(tarea_arranque, "Arranque", PILA_TAREA, NULL, PRIO_ARRANQUE, NULL) != pdPASS) {
        while (true) { tight_loop_contents(); }   // sin heap ni para arrancar
    }

    vTaskStartScheduler();   // no regresa si todo va bien

    while (true) { tight_loop_contents(); }
}
