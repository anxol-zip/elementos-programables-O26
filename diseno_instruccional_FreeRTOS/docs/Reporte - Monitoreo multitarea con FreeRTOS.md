---
subject: Elementos Programables I
professor: Juan Antonio Arizaga Silva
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

`FreeRTOSConfig.h` parte de los valores del proyecto `FreeRTOS_TimeDemo` visto en clase: scheduler preemptivo, tick de 1000 Hz (1 tick = 1 ms), prioridades 0 a 4, pila mínima de 256 palabras, heap de 16 KB con `heap_4` y un solo núcleo. Se agregaron `configUSE_MUTEXES`, `INCLUDE_eTaskGetState` e `INCLUDE_uxTaskGetStackHighWaterMark`, y las opciones que exige el port RP2350_ARM_NTZ: sin MPU ni TrustZone, FPU habilitada y `configMAX_SYSCALL_INTERRUPT_PRIORITY` en 16. Después de las pruebas se activó también `configCHECK_FOR_STACK_OVERFLOW` en 2: si una tarea se sale de su pila, el kernel llama a `vApplicationStackOverflowHook`, que detiene el sistema con el LED encendido fijo. Las corridas de la sección 5 se hicieron con esa revisión apagada; con los márgenes de pila medidos (sección 5.4) no debería dispararse.

## 4. Procedimiento

### 4.1 Configuración del proyecto

1. Se creó el proyecto para Pico SDK con la estructura de `FreeRTOS_TimeDemo`: `src/main.c`, `include/FreeRTOSConfig.h` y `CMakeLists.txt`.
2. Se integró FreeRTOS-Kernel desde el fork de Raspberry Pi. El kernel oficial solo trae el port de RP2040; el fork agrega `RP2350_ARM_NTZ`, que es el que usa la Pico 2 W. `CMakeLists.txt` elige el port según la plataforma y busca el kernel en `FREERTOS_KERNEL_PATH` o en `lib/FreeRTOS-Kernel`.
3. Se compiló para la Pico 2 W y para la Pico original. Las dos versiones compilaron sin advertencias en el código del proyecto con `-Wall -Wextra`.

### 4.2 Parte A. Scheduling

Las cuatro tareas se crean con `xTaskCreate()`, cada una con 512 palabras de pila (2 KB) y su prioridad. `main()` solo crea una tarea de arranque, con la prioridad más alta, e inicia el scheduler. Esa tarea espera hasta 10 s a que se abra el monitor serial, imprime el encabezado, crea el Mutex, el semáforo y las cuatro tareas con su `OK` o `ERROR`, y se borra con `vTaskDelete(NULL)`. Como tiene la prioridad más alta, las tareas que crea no corren hasta que ella termina, así que el encabezado sale completo y antes que cualquier otro mensaje. Las tareas periódicas usan `xTaskDelayUntil()` en lugar de `vTaskDelay()`: el periodo se mide desde el despertar anterior, así que no acumula el tiempo que la tarea tarda en imprimir. Ninguna tarea usa `sleep_ms()` ni esperas activas; toda espera es una llamada al kernel que deja la tarea en estado *Blocked*. Cada mensaje empieza con el nombre de la tarea, por ejemplo `[Task 1: LED on]`.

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

Todas las pruebas se corrieron en la Pico 2 W el 25 de noviembre de 2026. La salida del monitor serial se guardó con `screen -L` en `evidence/log_*.txt` (una corrida por archivo) y las capturas de pantalla están en `evidence/serial_*.png`. Los fragmentos de abajo están copiados de esos logs, sin editar.

### 5.1 Pruebas de validación

| # | Prueba | Criterio | Resultado |
| --- | --- | --- | --- |
| 1 | Creación de tareas e inicio del scheduler | `OK` en los tres objetos y las cuatro tareas, y `Iniciando tareas...` | Cumple: 7 `OK` en las ocho corridas |
| 2 | Ejecución periódica | El tick de Task 1 avanza de 500 en 500; Task 2 y Task 4 cada 1000 y 3000 ticks | Cumple: en `log_normal.txt`, Task 1 siempre a 500 ticks, muestras 1 a 73 sin saltos y 25 reportes cada 3000 ticks |
| 3 | Efecto de las prioridades | Cada 3000 ticks despiertan a la vez Task 1, 2 y 4 (el tick del reporte de Task 4): Task 2 imprime primero | Cumple: Task 2 imprimió primero en los 25 reportes |
| 4 | Acceso protegido al serial | El reporte de Task 4 siempre sale en cinco líneas seguidas | Cumple: 25 de 25 reportes completos en `log_normal.txt` y 18 de 18 en `log_boton.txt` |
| 5 | Atención de eventos | Cada pulsación produce un mensaje de Task 3; `boton` = `atendidos` y `perdidos` = 0 | Cumple: 18 pulsaciones, 18 atendidas, 0 perdidas, latencia de 0 ms en todas |
| 6 | Tarea de atención bloqueada | Entre eventos, Task 4 reporta `Task 3: Blocked` | Cumple: todos los reportes de todas las corridas |

```text title:"Arranque (log_normal.txt)"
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
Iniciando tareas...
```

Los ticks no empiezan en 0, sino en 502: las tareas se crean cuando se abre el monitor serial. En el tick del reporte de Task 4 coinciden las tres tareas periódicas, y siempre sale primero Task 2, que tiene la prioridad más alta de las tres:

```text title:"Coincidencia de Task 1, 2 y 4 (log_normal.txt)"
[Task 2: Monitoreo] muestra 10 | 100 km/h | 3800 rpm | 40 C | 12.60 V
[Task 1: LED on] tick = 9502
[Task 4: Diagnostico] ======== tick 9502 ========
[Task 4: Diagnostico] sensores: muestra 10, 100 km/h, 3800 rpm, 40 C
[Task 4: Diagnostico] eventos: boton 0, atendidos 0, perdidos 0 | Task 3: Blocked
[Task 4: Diagnostico] heap libre 4912 B | pila libre min (palabras) T1 401, T2 384, T3 468, T4 366
[Task 4: Diagnostico] ======== fin ========
```

Para la prueba del botón se presionó 18 veces, a veces en ráfaga. Las dos pulsaciones más cercanas estuvieron a 87 ms y las dos se contaron: el antirrebote de 50 ms no se come pulsaciones reales. Task 3 atendió cada evento en el mismo tick en que ocurrió, porque tiene la prioridad más alta y la interrupción pide el cambio de contexto con `portYIELD_FROM_ISR()`:

```text title:"Eventos del botón (log_boton.txt)"
[Task 3: Evento] boton #1 atendido | presionado en tick 1502, atendido en tick 1502 (latencia 0 ms)
[Task 3: Evento] boton #2 atendido | presionado en tick 1855, atendido en tick 1855 (latencia 0 ms)
[Task 3: Evento] boton #3 atendido | presionado en tick 2108, atendido en tick 2108 (latencia 0 ms)
...
[Task 3: Evento] boton #9 atendido | presionado en tick 3344, atendido en tick 3344 (latencia 0 ms)
[Task 4: Diagnostico] eventos: boton 9, atendidos 9, perdidos 0 | Task 3: Blocked
```

La latencia se mide en ticks de 1 ms, así que "0 ms" significa menos de un milisegundo, no cero absoluto.

### 5.2 Experimentos con el Mutex

El programa tiene dos parámetros al inicio de `main.c`: `USAR_MUTEX` activa o quita el Mutex del serial, y `PAUSA_ENTRE_LINEAS_MS` agrega una pausa entre las líneas del reporte de Task 4. Sin pausa, los cinco `printf` tardan microsegundos y la mezcla casi nunca se alcanza a ver, aunque el riesgo existe. La pausa agranda la ventana para hacerla visible. Tiene que ser de 300 ms: el reporte empieza en el mismo tick en que despiertan Task 1 y Task 2, y con 100 ms duraría 400 ms y terminaría antes de la siguiente activación de Task 1, a los 500 ms, así que nunca se mezclaría.

| Experimento | `USAR_MUTEX` | Pausa | Comportamiento esperado | Observado |
| --- | --- | --- | --- | --- |
| Normal | 1 | 0 ms | Reportes completos | 25 de 25 completos |
| Condición de carrera | 0 | 300 ms | Mensajes de Task 1 y Task 2 dentro del reporte de Task 4 | 26 de 26 reportes mezclados |
| Mutex retenido | 1 | 300 ms | Reporte completo; Task 1 imprime hasta 700 ms tarde y Task 2 unos 200 ms | 16 de 16 completos; Task 1 imprimió 200 o 700 ms tarde en cada reporte |

```text title:"Sin Mutex: el reporte de Task 4 se mezcla (log_sin_mutex.txt)"
[Task 4: Diagnostico] ======== tick 6502 ========
[Task 4: Diagnostico] sensores: muestra 7, 70 km/h, 2900 rpm, 34 C
[Task 1: LED off] tick = 7002
[Task 4: Diagnostico] eventos: boton 0, atendidos 0, perdidos 0 | Task 3: Blocked
[Task 4: Diagnostico] heap libre 4912 B | pila libre min (palabras) T1 401, T2 393, T3 470, T4 387
[Task 2: Monitoreo] muestra 8 |  80 km/h | 3200 rpm | 36 C | 12.54 V
[Task 1: LED on] tick = 7502
[Task 4: Diagnostico] ======== fin ========
```

Ninguna línea se parte a la mitad, porque el SDK serializa cada `printf`. Lo que se rompe es el reporte como unidad: Task 1 y Task 2 escriben en medio de él justo cuando les toca, a los 500 y 1000 ms.

```text title:"Mutex retenido: reporte completo, pero las demás tareas esperan (log_mutex_lento.txt)"
[Task 4: Diagnostico] ======== tick 3502 ========
[Task 4: Diagnostico] sensores: muestra 4, 40 km/h, 2000 rpm, 28 C
[Task 4: Diagnostico] eventos: boton 0, atendidos 0, perdidos 0 | Task 3: Blocked
[Task 4: Diagnostico] heap libre 4912 B | pila libre min (palabras) T1 392, T2 384, T3 468, T4 385
[Task 4: Diagnostico] ======== fin ========
[Task 2: Monitoreo] muestra 5 |  50 km/h | 2300 rpm | 30 C | 12.60 V
[Task 1: LED off] tick = 4702
[Task 1: LED on] tick = 4702
```

Task 4 tuvo el Mutex de 3502 a 4702. Task 1 debía imprimir en 4002 y en 4502, y las dos líneas salieron juntas en 4702: 700 y 200 ms tarde. Task 2 también esperó: su muestra de 4502 salió hasta que se liberó el Mutex. Mientras tanto, FreeRTOS aplica **herencia de prioridad**: Task 2 (prioridad 2) espera un Mutex que tiene Task 4 (prioridad 1), así que el kernel sube temporalmente a Task 4 a prioridad 2 para que termine pronto. Aun así, el retraso alcanza incluso al LED: Task 1 lo invierte antes de pedir el Mutex, pero mientras espera no puede hacer el siguiente cambio, que sale 200 ms tarde. Por eso el documento pide no hacer operaciones extensas con el Mutex tomado.

### 5.3 Experimento con las prioridades

Con `PRIO_INDICADOR 2` y `PRIO_MONITOREO 1`, Task 1 imprimió antes que Task 2 en los 11 reportes de `log_prio_invertida.txt`: el orden lo decide la prioridad, no el orden en que se crearon las tareas.

```text title:"Prioridades invertidas (log_prio_invertida.txt)"
[Task 1: LED on] tick = 3501
[Task 2: Monitoreo] muestra 4 |  40 km/h | 2000 rpm | 28 C | 12.52 V
[Task 4: Diagnostico] ======== tick 3502 ========
[Task 4: Diagnostico] sensores: muestra 3, 30 km/h, 1700 rpm, 26 C
```

El experimento dejó un efecto secundario que no se buscaba: Task 2 quedó con la misma prioridad que Task 4, y en 10 de los 11 reportes el diagnóstico mostró la muestra anterior (aquí, la 3 en vez de la 4). Entre tareas de igual prioridad el orden no está garantizado, y Task 4 copió los datos antes de que Task 2 los actualizara. Con las prioridades originales eso no pasó en ninguno de los 73 reportes de las cuatro corridas con prioridades normales. Es un argumento concreto para que el monitoreo tenga más prioridad que el diagnóstico.

### 5.4 Uso de memoria

En todas las corridas, Task 4 reportó 4912 B libres de los 16 KB del heap. El primer reporte de cada corrida muestra 2752 B porque la memoria de la tarea de arranque todavía no se libera; la tarea idle la libera después de que se borra. De las 512 palabras de pila de cada tarea, el mínimo libre que se observó fue de 380 en Task 1, 372 en Task 2, 399 en Task 3 y 364 en Task 4: ninguna estuvo cerca de desbordarse.

### 5.5 Problemas encontrados y ajustes

| Problema | Ajuste |
| --- | --- |
| El kernel oficial de FreeRTOS no trae port para RP2350 | Se usó el fork de Raspberry Pi, que incluye `RP2350_ARM_NTZ` |
| El LED integrado de la Pico 2 W no está en un GPIO | LED externo en GP15 |
| Pin del botón retenido en alto con pull-down interno (errata RP2350-E9, Práctica 3) | Pull-up interno y botón a GND; evento en flanco de bajada |
| El rebote al soltar el botón podía contar como evento | Antirrebote por estabilidad de la línea en los dos flancos |
| Con una pausa de 100 ms el experimento sin Mutex nunca mostraba la mezcla: el reporte terminaba antes de que despertara otra tarea | Pausa de 300 ms, para que el reporte se traslape con las activaciones de Task 1 y Task 2 |
| El encabezado no aparecía: el USB tardaba unos 6 s en conectarse y para entonces ya se había impreso. Antes de `vTaskStartScheduler()`, FreeRTOS deja enmascaradas las interrupciones desde el primer uso del kernel, así que esperar el USB dentro de `main()` no servía | La espera del monitor serial, el encabezado y la creación de objetos y tareas se movieron a una tarea de arranque de máxima prioridad que se borra al terminar. El USB se conecta en menos de 1 s |

## 6. Conclusiones

El Scheduler preemptivo de FreeRTOS permitió dividir la aplicación en cuatro tareas independientes, cada una con su propio ciclo y su propio periodo. En la placa, los periodos se cumplieron al tick durante todas las corridas, y cuando varias tareas despertaban a la vez siempre corrió primero la de mayor prioridad. Al invertir las prioridades se invirtió el orden, y apareció un efecto que no se esperaba: con el monitoreo y el diagnóstico en la misma prioridad, el reporte mostraba datos atrasados una muestra. Las prioridades no solo deciden quién corre primero, también qué tan frescos son los datos que ve cada tarea.

El Mutex resolvió un problema que no se ve en una línea aislada, sino en un mensaje de varias partes. Sin él, los 26 reportes de la prueba salieron mezclados; con él, ninguno. El experimento del Mutex retenido mostró el costo de una sección crítica larga: las otras tareas imprimieron hasta 700 ms tarde y hasta el parpadeo del LED se atrasó, aunque la herencia de prioridad reduzca la espera. La sección crítica debe ser el bloque completo, pero nada más que eso.

El semáforo binario permitió que la interrupción del botón hiciera lo mínimo y dejara el trabajo a una tarea. Task 3 pasó todo el tiempo en *Blocked* sin consumir CPU, y atendió las 18 pulsaciones en el mismo tick en que ocurrieron, sin perder ninguna. Un semáforo binario no cuenta eventos: si llegaran dos antes de que la tarea tome el primero, uno se perdería, y para eso existe el semáforo contador. En esta práctica no pasó, porque Task 3 tiene la prioridad más alta y atiende cada evento antes de que llegue el siguiente.

Lo que más costó no fueron los tres mecanismos, sino los detalles del arranque y de la medición: que el USB no se conecta antes de iniciar el scheduler, y que un experimento mal dimensionado (la pausa de 100 ms) no muestra el problema que quiere demostrar. Las dos cosas se descubrieron solo al correr el programa en la placa.

## Referencias

FreeRTOS. (s. f.). *FreeRTOS documentation: Kernel API reference*. https://www.freertos.org/

Learn Embedded Systems. (s. f.-a). *FreeRTOS on the Raspberry Pi Pico (RP2040) Part 3: Scheduling and Task Priorities* [Video]. YouTube. https://youtu.be/S7c0B9Y1x-M

Learn Embedded Systems. (s. f.-b). *FreeRTOS on the Raspberry Pi Pico (RP2040) Part 4: Mutex* [Video]. YouTube. https://youtu.be/WQM8bMvvs2c

Learn Embedded Systems. (s. f.-c). *FreeRTOS on the Raspberry Pi Pico (RP2040) Part 5: Semaphores* [Video]. YouTube. https://youtu.be/0mqlPds5rkU

Raspberry Pi Ltd. (2024). *RP2350 datasheet* (errata RP2350-E9). https://datasheets.raspberrypi.com/rp2350/rp2350-datasheet.pdf

Raspberry Pi Ltd. (s. f.). *FreeRTOS-Kernel: Raspberry Pi fork with RP2040 and RP2350 ports* [Repositorio de código]. GitHub. https://github.com/raspberrypi/FreeRTOS-Kernel

Raspberry Pi Ltd. (s. f.). *Raspberry Pi Pico-series C/C++ SDK*. https://datasheets.raspberrypi.com/pico/raspberry-pi-pico-c-sdk.pdf
