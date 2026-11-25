# Práctica integradora: Scheduling, Mutex y Semaphores en FreeRTOS

| | |
|---|---|
| **Materia** | Elementos Programables I |
| **Plataforma** | Raspberry Pi Pico 2 W (RP2350); también compila para la Pico original (RP2040) |
| **Modalidad** | Trabajo colaborativo, grupo B |
| **Equipo** | Chapatas |
| **Integrantes** | Angel Rugerio Jiménez #201720, Axel García Arellano #201251, Yohualli Ollin Luna Reyes #189670, Diego Navarro Sánchez #202497 |

Código en [`code/`](code/) · capturas en [`evidence/`](evidence/) · presentación y reporte en [`docs/`](docs/)

## 1. Objetivo

Desarrollar una aplicación multitarea que simula el monitoreo de un vehículo. El **Scheduler** de FreeRTOS administra cuatro tareas con distintas prioridades. Un **Mutex** protege el puerto serial USB CDC, que todas comparten para diagnóstico, y un **semáforo binario** sincroniza la atención de un evento generado con un botón.

## 2. Hardware

| Elemento | GPIO | Configuración |
|----------|------|---------------|
| LED | GP15 | Salida, LED externo con 330 Ω a GND |
| Botón | GP13 | Entrada con pull-up interno, botón a **GND** |
| Consola | USB | USB CDC (`pico_enable_stdio_usb`) |

Con el pull-up, GP13 lee `1` con el botón libre y `0` al presionarlo; el evento se genera en el **flanco de bajada**.

- **LED externo:** en la Pico 2 W el LED integrado está en el chip inalámbrico (CYW43), no en un GPIO. En la Pico original el código usa el LED integrado (GPIO25).
- **Pull-up en lugar de pull-down:** en la Práctica 3 el botón iba a 3.3 V con pull-down y a veces se quedaba leyendo `1` (errata RP2350-E9). Con pull-up y el botón a GND la errata no aplica. Solo hay que mover el cable del botón de 3V3 a GND.

## 3. Arquitectura

| Tarea | Responsabilidad | Prioridad | Activación |
|-------|-----------------|:---------:|------------|
| Task 1 – Indicador | Invierte el LED e imprime `[Task 1: LED on/off]` | 1 | Periódica, 500 ms (`xTaskDelayUntil`) |
| Task 2 – Monitoreo | Actualiza velocidad, rpm, temperatura y batería simuladas | 2 | Periódica, 1000 ms (`xTaskDelayUntil`) |
| Task 3 – Eventos | Espera el semáforo y atiende la pulsación del botón | 3 | Por evento (`xSemaphoreTake`) |
| Task 4 – Diagnóstico | Imprime un reporte de estado de cinco líneas | 1 | Periódica, 3000 ms (`xTaskDelayUntil`) |

```text
                 ┌──────────────┐  xSemaphoreGiveFromISR   ┌───────────────────┐
  Botón GP13 ──▶ │ ISR de GPIO  │ ───── sem_evento ──────▶ │ Task 3 Eventos (3)│──┐
                 └──────────────┘                          └───────────────────┘  │
                                                                                  │
  ┌────────────────────┐   mutex_datos   ┌─────────────┐   ┌────────────────────┐ │
  │ Task 2 Monitoreo(2)│ ──escribe────▶  │  sensores   │ ◀─lee── Task 4 Diag (1)│ │
  └────────────────────┘                 └─────────────┘   └────────────────────┘ │
            │                                                       │             │
  ┌────────────────────┐                                            │             │
  │ Task 1 Indicador(1)│── LED GP15                                 │             │
  └────────────────────┘                                            │             │
            │                     mutex_serial                      │             │
            └──────────────────▶ printf USB CDC ◀───────────────────┴─────────────┘
```

**Justificación de las prioridades** (son las sugeridas por el documento):

- **Task 3 (3), la más alta:** un evento del vehículo debe atenderse en cuanto ocurre. Al dar el semáforo, la ISR pide un cambio de contexto (`portYIELD_FROM_ISR`) y Task 3 interrumpe a cualquier otra tarea.
- **Task 2 (2):** el muestreo de sensores es periódico y no debe retrasarse porque otra tarea esté imprimiendo.
- **Task 1 y Task 4 (1):** el parpadeo y el reporte no son críticos en tiempo. Al tener la misma prioridad, cuando las dos están listas se turnan (*time slicing*).

## 4. Compilación

El proyecto usa el fork de FreeRTOS-Kernel de Raspberry Pi, que trae los ports `RP2040`, `RP2350_ARM_NTZ` y `RP2350_RISC-V`; el kernel oficial solo trae el de RP2040. `CMakeLists.txt` elige el port según `PICO_PLATFORM` y busca el kernel en este orden:

1. La variable de entorno `FREERTOS_KERNEL_PATH`.
2. `code/lib/FreeRTOS-Kernel`.

```bash
cd code
git clone https://github.com/raspberrypi/FreeRTOS-Kernel lib/FreeRTOS-Kernel
```

Se probó con el commit `4f7299d` del fork (FreeRTOS V11.1.0+) y el Pico SDK 2.3.1. Después:

1. Abrir [`code/`](code/) en Visual Studio Code con la extensión Raspberry Pi Pico.
2. Compilar; se genera `build/FreeRTOS_Monitoreo.uf2`.
3. Cargarlo con **Run Project (USB)** o por BOOTSEL.
4. Abrir `/dev/ttyACM0` en el Serial Monitor de VS Code o con `screen /dev/ttyACM0 115200`. `main()` espera hasta 5 s a que se abra el puerto antes de imprimir el encabezado.

Para la Pico original: `PICO_BOARD=pico` y `PICO_PLATFORM=rp2040` en `CMakeLists.txt`.

| Archivo | Contenido |
|---------|-----------|
| [`code/src/main.c`](code/src/main.c) | Tareas, ISR del botón, Mutex y semáforo |
| [`code/include/FreeRTOSConfig.h`](code/include/FreeRTOSConfig.h) | Configuración del kernel: los valores de `FreeRTOS_TimeDemo` más los que piden el Mutex, el semáforo y el port de RP2350 |
| [`code/CMakeLists.txt`](code/CMakeLists.txt) | Selección de placa, port y kernel |

## 5. Implementación

### Parte A. Scheduling

- Las cuatro tareas se crean con `xTaskCreate()` en `main()`, y se imprime `OK`/`ERROR` por cada una antes de `vTaskStartScheduler()`.
- Las periódicas usan `xTaskDelayUntil()`: el periodo es fijo aunque imprimir tarde unos milisegundos (no hay deriva, a diferencia de `vTaskDelay()`).
- Ninguna tarea usa `sleep_ms()` ni esperas activas: toda espera es una llamada del kernel que deja la tarea en **Blocked**.
- Cada mensaje empieza con el nombre de la tarea (`[Task 1: LED on]`, `[Task 2: Monitoreo]`, …).
- Pila de 512 palabras (2 KB) por tarea y heap de 16 KB, igual que en `FreeRTOS_TimeDemo`. Task 4 reporta el heap libre y la pila mínima libre de cada tarea (`uxTaskGetStackHighWaterMark`) para comprobar que alcanzan.

### Parte B. Mutex

- `mutex_serial = xSemaphoreCreateMutex()` protege el puerto serial. Todas las tareas imprimen entre `xSemaphoreTake(mutex_serial, portMAX_DELAY)` y `xSemaphoreGive(mutex_serial)`.
- **Qué protege exactamente:** el Pico SDK ya serializa cada `printf` por separado, así que una sola línea nunca se parte. Lo que no garantiza es que un mensaje de **varias** llamadas salga junto. El reporte de Task 4 son cinco `printf` seguidos: sin Mutex, Task 1 o Task 2 pueden imprimir en medio.
- **Sección crítica corta:** las tareas juntan sus datos antes de tomar el Mutex y lo liberan en cuanto terminan de imprimir. Dentro de la sección crítica solo hay `printf`.
- Un segundo Mutex, `mutex_datos`, protege la estructura `sensores`, que Task 2 escribe y Task 4 lee. Cada tarea copia la estructura y suelta el Mutex antes de imprimir: nunca se tienen los dos Mutex a la vez.

### Parte C. Semáforo binario

- `sem_evento = xSemaphoreCreateBinary()` se crea **vacío**, así que Task 3 se queda bloqueada en `xSemaphoreTake(sem_evento, portMAX_DELAY)` desde el arranque.
- El botón genera una interrupción de GPIO. La ISR (`button_isr`) **no imprime**: valida la pulsación, guarda el tick, da el semáforo con `xSemaphoreGiveFromISR()` y llama a `portYIELD_FROM_ISR()`.
- **Prioridad de la interrupción:** en el RP2350 una ISR que llama funciones `...FromISR()` debe tener una prioridad numéricamente mayor o igual que `configMAX_SYSCALL_INTERRUPT_PRIORITY` (16). Task 3 fija la IRQ del banco de GPIO en `PICO_DEFAULT_IRQ_PRIORITY` (0x80) antes de habilitarla.
- **Antirrebote:** la ISR recibe los dos flancos y solo cuenta una bajada si la línea llevaba 50 ms sin cambiar. Una ventana de tiempo simple sobre el flanco de bajada (como en `ejercicio_p3`) cuenta como evento falso el rebote al **soltar** un botón que se mantuvo presionado.
- Task 3 imprime el tick en que se presionó el botón, el tick en que se atendió y la latencia. Task 4 reporta el estado de Task 3 con `eTaskGetState()`: entre eventos debe salir `Blocked`.
- La ISR cuenta como **perdido** un evento si el semáforo ya estaba en 1: un semáforo binario no acumula. Como Task 3 tiene la prioridad más alta y la ISR pide el cambio de contexto, se espera que el contador quede en 0.

## 6. Salida esperada

Esta salida está deducida del código, no copiada del monitor; se reemplaza por las capturas reales en [§8](#8-evidencias).

```text
=== Monitoreo multitarea con FreeRTOS V11.1.0+ ===
Tick rate: 1000 Hz | prioridades 0..4 | LED GP15 | boton GP13
Mutex del serial: activo | pausa entre lineas de Task 4: 0 ms

Mutex serial:     OK
Mutex datos:      OK
Semaforo binario: OK
Task 1 Indicador   (prio 1,  500 ms): OK
Task 2 Monitoreo   (prio 2, 1000 ms): OK
Task 3 Eventos     (prio 3, boton):   OK
Task 4 Diagnostico (prio 1, 3000 ms): OK
Iniciando scheduler...

[Task 2: Monitoreo] muestra 1 |  10 km/h | 1100 rpm | 22 C | 12.58 V
[Task 1: LED on] tick = 0
[Task 4: Diagnostico] ======== tick 0 ========
...
[Task 3: Evento] boton #1 atendido | presionado en tick 4211, atendido en tick 4211 (latencia 0 ms)
```

Al arrancar el scheduler las cuatro tareas están listas. Corre primero Task 3 (prioridad 3), que habilita la interrupción y se bloquea. Luego Task 2 (prioridad 2) y después Task 1 y Task 4 (prioridad 1), por turnos.

## 7. Pruebas y experimentos

### Pruebas de validación

| # | Prueba | Cómo se comprueba |
|---|--------|-------------------|
| 1 | Las tareas se crean y el scheduler inicia | Encabezado con `OK` en los tres objetos y las cuatro tareas, seguido de `Iniciando scheduler...` |
| 2 | Las tareas periódicas respetan su periodo | El `tick` de Task 1 avanza de 500 en 500 y las muestras de Task 2 y los reportes de Task 4 avanzan cada 1000 y cada 3000 ticks |
| 3 | Prioridades | En los ticks múltiplos de 3000 despiertan Task 1, 2 y 4 a la vez: Task 2 imprime primero |
| 4 | Acceso protegido al serial | El reporte de Task 4 siempre sale en cinco líneas seguidas, sin mensajes intercalados |
| 5 | Atención de eventos | Cada pulsación produce un `[Task 3: Evento]`; en Task 4, `boton` = `atendidos` y `perdidos` = 0 |
| 6 | Task 3 bloqueada entre eventos | Task 4 reporta `Task 3: Blocked` |

### Experimentos

Se cambian los dos parámetros al inicio de `main.c` y se recompila:

| Experimento | `USAR_MUTEX` | `PAUSA_ENTRE_LINEAS_MS` | Qué se espera observar |
|-------------|:------------:|:-----------------------:|------------------------|
| Normal | 1 | 0 | Reportes de Task 4 completos |
| Condición de carrera | 0 | 100 | Mensajes de Task 1 y Task 2 **dentro** del reporte de Task 4 |
| Mutex retenido demasiado | 1 | 100 | El reporte sale completo, pero los mensajes de Task 1 y Task 2 se retrasan hasta 400 ms, porque esas tareas quedan bloqueadas esperando el Mutex. El LED sigue parpadeando a tiempo, porque Task 1 lo invierte antes de pedir el Mutex. Por eso la sección crítica debe ser corta |
| Prioridades invertidas | 1 | 0 | Con `PRIO_INDICADOR 2` y `PRIO_MONITOREO 1`, en los ticks que coinciden Task 1 imprime antes que Task 2 |

`PAUSA_ENTRE_LINEAS_MS` solo existe para agrandar la ventana de la condición de carrera: sin pausa, los cinco `printf` tardan microsegundos y la mezcla casi nunca se alcanza a ver, aunque el riesgo sigue ahí.

## 8. Evidencias

> [!NOTE]
> Pendiente: capturas del monitor serial y video de máximo 3 minutos en la placa.

| Evidencia | Archivo |
|-----------|---------|
| Arranque: creación de tareas, Mutex y semáforo | `evidence/serial_arranque.png` |
| Ejecución periódica de las cuatro tareas | `evidence/serial_tareas.png` |
| Reporte de Task 4 completo (con Mutex) | `evidence/serial_mutex.png` |
| Reporte mezclado (experimento sin Mutex) | `evidence/serial_sin_mutex.png` |
| Atención de varios eventos del botón | `evidence/serial_eventos.png` |
| Video demostrativo | [enlace] |

## 9. Observaciones y ajustes

- El documento pide la Pico RP2040 o la Pico 2 W; se usó la Pico 2 W, y el `CMakeLists.txt` también compila para RP2040.
- El kernel oficial de FreeRTOS no trae port para RP2350, así que se usa el fork de Raspberry Pi.
- El botón se cambió a pull-up con el botón a GND por la errata RP2350-E9 que apareció en la Práctica 3.
- El antirrebote revisa la estabilidad de la línea en los dos flancos para no contar el rebote al soltar el botón.
