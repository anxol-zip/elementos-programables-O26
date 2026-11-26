// FreeRTOSConfig.h - Monitoreo multitarea con FreeRTOS
// Basado en la configuracion de FreeRTOS_TimeDemo (clase) y en la del Pico SDK
// para RP2040/RP2350. Los valores marcados "clase" son los mismos del TimeDemo.

#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

// ---------- Scheduler ----------
#define configUSE_PREEMPTION                    1       // clase: scheduler preemptivo
#define configUSE_TIME_SLICING                  1       // clase: round-robin entre iguales
#define configUSE_TICKLESS_IDLE                 0
#define configTICK_RATE_HZ                      ((TickType_t)1000)  // clase: 1 tick = 1 ms
#define configMAX_PRIORITIES                    5       // clase: prioridades 0..4
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_16_BIT_TICKS                  0

// ---------- Memoria ----------
#define configMINIMAL_STACK_SIZE                ((configSTACK_DEPTH_TYPE)256)  // clase, en palabras
#define configSTACK_DEPTH_TYPE                  uint32_t
#define configSUPPORT_STATIC_ALLOCATION         0
#define configSUPPORT_DYNAMIC_ALLOCATION        1
#define configTOTAL_HEAP_SIZE                   (16 * 1024)  // clase; heap_4
#define configAPPLICATION_ALLOCATED_HEAP        0
#define configCHECK_FOR_STACK_OVERFLOW          2       // detecta desbordes de pila; ver vApplicationStackOverflowHook en main.c
#define configUSE_MALLOC_FAILED_HOOK            0

// ---------- Mutex y semaforos (Partes B y C) ----------
#define configUSE_MUTEXES                       1
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           1
#define configQUEUE_REGISTRY_SIZE               8

// ---------- Hooks y trazas ----------
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configUSE_TRACE_FACILITY                1
#define configUSE_STATS_FORMATTING_FUNCTIONS    0
#define configGENERATE_RUN_TIME_STATS           0
#define configUSE_CO_ROUTINES                   0
#define configMESSAGE_BUFFER_LENGTH_TYPE        size_t

// ---------- Software timers ----------
// Esta practica no crea timers; se dejan habilitados como en la configuracion
// de ejemplo del SDK (los usa pico_async_context_freertos, p. ej. con Wi-Fi)
#define configUSE_TIMERS                        1
#define configTIMER_TASK_PRIORITY               (configMAX_PRIORITIES - 1)
#define configTIMER_QUEUE_LENGTH                10
#define configTIMER_TASK_STACK_DEPTH            256

// ---------- Nucleos (port SMP de RP2040/RP2350) ----------
// clase: FreeRTOS en un solo nucleo
#if FREE_RTOS_KERNEL_SMP
#ifndef configNUMBER_OF_CORES
#define configNUMBER_OF_CORES                   1
#endif
#define configNUM_CORES                         configNUMBER_OF_CORES
#define configTICK_CORE                         0
#define configRUN_MULTIPLE_PRIORITIES           1
#define configUSE_PASSIVE_IDLE_HOOK             0
#endif

// ---------- Integracion con el Pico SDK ----------
// Permite que los mutex/semaforos internos del SDK (p. ej. el de stdio)
// bloqueen la tarea en vez de hacer espera activa
#define configSUPPORT_PICO_SYNC_INTEROP         1
#define configSUPPORT_PICO_TIME_INTEROP         1

#include <assert.h>
#define configASSERT(x)                         assert(x)

// ---------- Funciones incluidas ----------
#define INCLUDE_vTaskPrioritySet                1
#define INCLUDE_uxTaskPriorityGet               1
#define INCLUDE_vTaskDelete                     1
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_xTaskDelayUntil                 1
#define INCLUDE_xTaskGetSchedulerState          1
#define INCLUDE_xTaskGetCurrentTaskHandle       1
#define INCLUDE_eTaskGetState                   1   // Task 4 reporta el estado de Task 3
#define INCLUDE_uxTaskGetStackHighWaterMark     1
#define INCLUDE_xTimerPendFunctionCall          1

// ---------- RP2350 (Cortex-M33) ----------
// Valores que exige el port RP2350_ARM_NTZ (ver su README)
#if PICO_RP2350
#define configENABLE_MPU                        0
#define configENABLE_TRUSTZONE                  0
#define configRUN_FREERTOS_SECURE_ONLY          1
#define configENABLE_FPU                        1
// Las ISR que llaman funciones ...FromISR() deben tener una prioridad
// numericamente >= este valor (0 es la mas urgente en Cortex-M)
#define configMAX_SYSCALL_INTERRUPT_PRIORITY    16
#endif

#endif // FREERTOS_CONFIG_H
