---
subject: Elementos Programables I
---

_201720 Angel Rugerio Jiménez_
_201251 Axel García Arellano_
_189670 Yohualli Ollin Luna Reyes_
_202497 Diego Navarro Sánchez_

# Implementación de un sistema de monitoreo multitarea con FreeRTOS

## 1. Objetivo

Desarrollar una aplicación multitarea sobre la Raspberry Pi Pico 2 W que use el **Scheduler** de FreeRTOS para administrar tareas con distintas prioridades, un **Mutex** para proteger el acceso al puerto serial y un **semáforo binario** para sincronizar la atención de eventos.

La aplicación simula el monitoreo de un vehículo. Cuatro tareas trabajan de forma independiente: una indica actividad con un LED, otra actualiza variables simuladas de sensores, otra atiende un evento generado con un botón y otra emite reportes de diagnóstico. Todas comparten el puerto serial USB CDC como recurso de diagnóstico.

## 2. Materiales

| Material | Uso |
| --- | --- |
| Raspberry Pi Pico 2 W (RP2350) | Microcontrolador. El proyecto también compila para la Pico original (RP2040) |
| LED y resistencia de 330 Ω | Indicador de actividad en GP15 |
| Botón pulsador | Generador de eventos en GP13, con pull-up interno y el botón a GND |
| Cable USB de datos | Alimentación, carga del programa y monitor serial USB CDC |
| Visual Studio Code con la extensión Raspberry Pi Pico | Edición, compilación y carga |
| Pico SDK 2.3.1 y toolchain Arm GCC 15.2 | Compilación en C |
| FreeRTOS-Kernel V11.1.0+ (fork de Raspberry Pi) | Kernel de tiempo real con los ports de RP2040 y RP2350 |

En la Pico 2 W el LED integrado está conectado al chip inalámbrico (CYW43) y no a un GPIO, por eso se usa un LED externo. El botón va a GND con pull-up interno porque, en la Práctica 3, el pull-down interno del RP2350 dejó el pin retenido en alto (errata RP2350-E9).

## 3. Arquitectura

### 3.1 Tareas

| Tarea | Responsabilidad | Prioridad | Activación |
| --- | --- | --- | --- |
| Task 1 – Indicador | Invertir el LED e imprimir su estado | 1 | Periódica, 500 ms |
| Task 2 – Monitoreo | Actualizar velocidad, rpm, temperatura y batería simuladas | 2 | Periódica, 1000 ms |
| Task 3 – Eventos | Esperar el semáforo y atender el evento del botón | 3 | Por evento |
| Task 4 – Diagnóstico | Emitir un reporte de estado de cinco líneas | 1 | Periódica, 3000 ms |

Las prioridades son las sugeridas por el documento de la actividad. Task 3 tiene la más alta porque un evento del vehículo debe atenderse en cuanto ocurre: interrumpe a cualquier otra tarea. Task 2 va en segundo lugar para que el muestreo de sensores no se retrase cuando otra tarea imprime. Task 1 y Task 4 no son críticas en tiempo; al tener la misma prioridad, el scheduler las alterna cuando ambas están listas (*time slicing*).

### 3.2 Mecanismos de sincronización

| Objeto | Tipo | Quién lo usa | Para qué |
| --- | --- | --- | --- |
| `mutex_serial` | Mutex | Las cuatro tareas | Exclusión mutua sobre el puerto serial USB CDC |
| `mutex_datos` | Mutex | Task 2 (escribe), Task 4 (lee) | Proteger la estructura de sensores compartida |
| `sem_evento` | Semáforo binario | ISR del botón (da), Task 3 (toma) | Señalar que ocurrió un evento |

### 3.3 Configuración del kernel

`FreeRTOSConfig.h` parte de los valores del proyecto `FreeRTOS_TimeDemo` visto en clase: scheduler preemptivo, tick de 1000 Hz (1 tick = 1 ms), prioridades 0 a 4, pila mínima de 256 palabras, heap de 16 KB con `heap_4` y un solo núcleo. Se agregaron `configUSE_MUTEXES`, `INCLUDE_eTaskGetState` e `INCLUDE_uxTaskGetStackHighWaterMark`, y las opciones que exige el port RP2350_ARM_NTZ: sin MPU ni TrustZone, FPU habilitada y `configMAX_SYSCALL_INTERRUPT_PRIORITY` en 16.

## 4. Procedimiento

### 4.1 Configuración del proyecto

1. Se creó el proyecto para Pico SDK con la estructura de `FreeRTOS_TimeDemo`: `src/main.c`, `include/FreeRTOSConfig.h` y `CMakeLists.txt`.
2. Se integró FreeRTOS-Kernel desde el fork de Raspberry Pi. El kernel oficial solo trae el port de RP2040; el fork agrega `RP2350_ARM_NTZ`, que es el que usa la Pico 2 W. `CMakeLists.txt` elige el port según la plataforma y busca el kernel en `FREERTOS_KERNEL_PATH` o en `lib/FreeRTOS-Kernel`.
3. Se compiló para la Pico 2 W y para la Pico original. Las dos versiones compilaron sin advertencias en el código del proyecto con `-Wall -Wextra`.

### 4.2 Parte A. Scheduling

Las cuatro tareas se crean con `xTaskCreate()`, cada una con 512 palabras de pila (2 KB) y su prioridad. `main()` imprime `OK` o `ERROR` por cada tarea y luego llama a `vTaskStartScheduler()`. Las tareas periódicas usan `xTaskDelayUntil()` en lugar de `vTaskDelay()`: el periodo se mide desde el despertar anterior, así que no acumula el tiempo que la tarea tarda en imprimir. Ninguna tarea usa `sleep_ms()` ni esperas activas; toda espera es una llamada al kernel que deja la tarea en estado *Blocked*. Cada mensaje empieza con el nombre de la tarea, por ejemplo `[Task 1: LED on]`.

### 4.3 Parte B. Mutex

El Pico SDK ya serializa cada llamada a `printf` por separado, así que una línea nunca se parte. Lo que el SDK no garantiza es que un mensaje formado por **varias** llamadas salga completo: el reporte de Task 4 son cinco `printf` seguidos y, sin protección, Task 1 o Task 2 pueden imprimir en medio. Esa es la sección crítica que protege `mutex_serial`.

```c title:"Sección crítica de Task 4 (resumen)"
// Los datos se juntan antes de tomar el Mutex
xSemaphoreTake(mutex_datos, portMAX_DELAY);
copia = sensores;
xSemaphoreGive(mutex_datos);

xSemaphoreTake(mutex_serial, portMAX_DELAY);
printf("[Task 4: Diagnostico] ======== tick %lu ========\n", ...);
/* ... tres líneas más ... */
printf("[Task 4: Diagnostico] ======== fin ========\n");
xSemaphoreGive(mutex_serial);
```

Para no retener el Mutex más de lo necesario, cada tarea prepara sus datos antes de tomarlo y lo libera en cuanto termina de imprimir. Task 2 y Task 4 copian la estructura de sensores bajo `mutex_datos` y lo sueltan antes de pedir `mutex_serial`: ninguna tarea tiene los dos Mutex a la vez, así que no hay riesgo de interbloqueo.

### 4.4 Parte C. Semáforo binario

`xSemaphoreCreateBinary()` crea el semáforo vacío, así que Task 3 queda bloqueada en `xSemaphoreTake(sem_evento, portMAX_DELAY)` desde el arranque. El botón genera una interrupción de GPIO. La rutina de interrupción no imprime: valida la pulsación, guarda el tick, da el semáforo con `xSemaphoreGiveFromISR()` y llama a `portYIELD_FROM_ISR()` para que Task 3 corra al salir de la interrupción, sin esperar al siguiente tick.

```c title:"Rutina de interrupción del botón (resumen)"
static void button_isr(uint gpio, uint32_t events) {
    /* ... antirrebote ... */
    eventos_boton++;
    tick_evento = ahora;
    BaseType_t despertar_tarea = pdFALSE;
    if (xSemaphoreGiveFromISR(sem_evento, &despertar_tarea) != pdPASS) {
        eventos_perdidos++;   // el semáforo ya estaba en 1
    }
    portYIELD_FROM_ISR(despertar_tarea);
}
```

En el RP2350, una interrupción que llama funciones `...FromISR()` debe tener una prioridad numéricamente mayor o igual que `configMAX_SYSCALL_INTERRUPT_PRIORITY`. Task 3 fija la prioridad de la IRQ de GPIO en `PICO_DEFAULT_IRQ_PRIORITY` (0x80) antes de habilitarla. La interrupción se habilita dentro de Task 3, cuando el semáforo ya existe y el scheduler ya corre.

El antirrebote recibe los dos flancos y solo cuenta un flanco de bajada si la línea llevaba 50 ms sin cambiar. Una ventana de tiempo aplicada solo al flanco de bajada cuenta como evento el rebote al soltar un botón que se mantuvo presionado.

## 5. Pruebas y resultados

> [!warning] Pendiente
> Esta sección se completa con las capturas del monitor serial en la placa. Lo que está escrito abajo es el comportamiento esperado según el código.

### 5.1 Pruebas de validación

| # | Prueba | Criterio | Resultado |
| --- | --- | --- | --- |
| 1 | Creación de tareas e inicio del scheduler | `OK` en los tres objetos y las cuatro tareas, y `Iniciando scheduler...` | Pendiente |
| 2 | Ejecución periódica | El tick de Task 1 avanza de 500 en 500; Task 2 y Task 4 cada 1000 y 3000 ticks | Pendiente |
| 3 | Efecto de las prioridades | En los ticks múltiplos de 3000 despiertan Task 1, 2 y 4: Task 2 imprime primero | Pendiente |
| 4 | Acceso protegido al serial | El reporte de Task 4 siempre sale en cinco líneas seguidas | Pendiente |
| 5 | Atención de eventos | Cada pulsación produce un mensaje de Task 3; `boton` = `atendidos` y `perdidos` = 0 | Pendiente |
| 6 | Tarea de atención bloqueada | Entre eventos, Task 4 reporta `Task 3: Blocked` | Pendiente |

### 5.2 Experimentos con el Mutex

El programa tiene dos parámetros al inicio de `main.c`: `USAR_MUTEX` activa o quita el Mutex del serial, y `PAUSA_ENTRE_LINEAS_MS` agrega una pausa entre las líneas del reporte de Task 4. Sin pausa, los cinco `printf` tardan microsegundos y la mezcla casi nunca se alcanza a ver, aunque el riesgo existe. La pausa agranda la ventana para hacerla visible.

| Experimento | `USAR_MUTEX` | Pausa | Comportamiento esperado | Observado |
| --- | --- | --- | --- | --- |
| Normal | 1 | 0 ms | Reportes completos | Pendiente |
| Condición de carrera | 0 | 100 ms | Mensajes de Task 1 y Task 2 dentro del reporte de Task 4 | Pendiente |
| Mutex retenido | 1 | 100 ms | Reporte completo; los mensajes de Task 1 y Task 2 se retrasan hasta 400 ms | Pendiente |

En el tercer experimento, Task 2 (prioridad 2) queda bloqueada esperando un Mutex que tiene Task 4 (prioridad 1). FreeRTOS aplica **herencia de prioridad**: sube temporalmente a Task 4 a prioridad 2 para que termine pronto y libere el recurso. Aun así, el mensaje de Task 2 se retrasa. Por eso el documento pide no hacer operaciones extensas mientras se tiene el Mutex. El LED sigue parpadeando a tiempo porque Task 1 lo invierte antes de pedir el Mutex.

### 5.3 Experimento con las prioridades

Con `PRIO_INDICADOR 2` y `PRIO_MONITOREO 1`, en los ticks que coinciden Task 1 debe imprimir antes que Task 2. Resultado: pendiente.

### 5.4 Problemas encontrados y ajustes

| Problema | Ajuste |
| --- | --- |
| El kernel oficial de FreeRTOS no trae port para RP2350 | Se usó el fork de Raspberry Pi, que incluye `RP2350_ARM_NTZ` |
| El LED integrado de la Pico 2 W no está en un GPIO | LED externo en GP15 |
| Pin del botón retenido en alto con pull-down interno (errata RP2350-E9, Práctica 3) | Pull-up interno y botón a GND; evento en flanco de bajada |
| El rebote al soltar el botón podía contar como evento | Antirrebote por estabilidad de la línea en los dos flancos |
| Mensajes iniciales perdidos si el monitor serial se abre tarde | `main()` espera hasta 5 s a que se conecte el USB |

## 6. Conclusiones

> [!warning] Pendiente
> Revisar y completar con lo observado en la placa.

El Scheduler preemptivo de FreeRTOS permite dividir la aplicación en tareas independientes, cada una con su propio ciclo. Las prioridades deciden qué tarea corre cuando varias están listas: la de eventos interrumpe a las demás y el muestreo de sensores no se retrasa por el diagnóstico. Como las tareas pasan casi todo el tiempo en *Blocked*, el procesador queda libre para la de mayor prioridad que lo necesite.

El Mutex resolvió un problema que no se ve en una línea aislada, sino en un mensaje de varias partes: el puerto serial es un recurso compartido y su sección crítica es el bloque completo, no cada `printf`. La sección crítica debe ser lo más corta posible: tenerla tomada durante una operación larga bloquea a otras tareas, incluso de mayor prioridad.

El semáforo binario permitió que la interrupción del botón hiciera lo mínimo y dejara el trabajo a una tarea. Mientras no hay evento, esa tarea no consume CPU, y al llegar el evento se ejecuta de inmediato por tener la prioridad más alta. Un semáforo binario no cuenta eventos: si llegaran dos antes de que la tarea tome el primero, uno se perdería. Para eso existe el semáforo contador.

## Referencias

FreeRTOS. (s. f.). *FreeRTOS documentation: Kernel API reference*. https://www.freertos.org/

Learn Embedded Systems. (s. f.-a). *FreeRTOS on the Raspberry Pi Pico (RP2040) Part 3: Scheduling and Task Priorities* [Video]. YouTube. https://youtu.be/S7c0B9Y1x-M

Learn Embedded Systems. (s. f.-b). *FreeRTOS on the Raspberry Pi Pico (RP2040) Part 4: Mutex* [Video]. YouTube. https://youtu.be/WQM8bMvvs2c

Learn Embedded Systems. (s. f.-c). *FreeRTOS on the Raspberry Pi Pico (RP2040) Part 5: Semaphores* [Video]. YouTube. https://youtu.be/0mqlPds5rkU

Raspberry Pi Ltd. (2024). *RP2350 datasheet* (errata RP2350-E9). https://datasheets.raspberrypi.com/rp2350/rp2350-datasheet.pdf

Raspberry Pi Ltd. (s. f.). *FreeRTOS-Kernel: Raspberry Pi fork with RP2040 and RP2350 ports* [Repositorio de código]. GitHub. https://github.com/raspberrypi/FreeRTOS-Kernel

Raspberry Pi Ltd. (s. f.). *Raspberry Pi Pico-series C/C++ SDK*. https://datasheets.raspberrypi.com/pico/raspberry-pi-pico-c-sdk.pdf
