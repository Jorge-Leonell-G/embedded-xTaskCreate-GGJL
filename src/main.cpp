#include <Arduino.h>
#include <Arduino_FreeRTOS.h>

#define RED    6
#define YELLOW 7
#define BLUE   8

#define WORKER_STACK   128   // bytes para el puerto AVR, i.e. tareas sin Serial
#define MONITOR_STACK  224   // bytes para el monitor que requiere más pila por Serial.print
#define T_REPORTE_MS   1000  // periodo del monitor de 1 segundo

// struct para inyectar configuración distinta mediante pvParameters
typedef struct {
  uint8_t pin;
  uint16_t periodoMs;
  volatile uint32_t *contador;
} LedConfig_t;

// Contadores de ciclos de cada tarea
volatile uint32_t RedProfiler = 0;
volatile uint32_t YellowProfiler = 0;
volatile uint32_t BlueProfiler = 0;

// Structs de configuración para cada LED. El LED azul no requiere struct al ser manejado por una blueDedicatedTask() sin param.
LedConfig_t cfgRed = { RED, 250, &RedProfiler };
LedConfig_t cfgYellow = { YELLOW, 500, &YellowProfiler };

// Handles de tareas para suspender y reanudar la tarea del LED azul desde el monitor
TaskHandle_t yellow_Handle = NULL;
TaskHandle_t blue_Handle = NULL;
TaskHandle_t monitor_Handle = NULL;

// Esta func permite leer un contador, evitando que se interrumpa la lectura por otra tarea que modifique el value
static uint32_t leerContador(volatile uint32_t *c) {
  taskENTER_CRITICAL(); // Proteccion de las variables de 32 bits, ya que el AVR es de 8 bits y puede interrumpirse la lectura por otra tarea que modifique el value
  uint32_t valor = *c;
  taskEXIT_CRITICAL();
  return valor;
}

// Esta func generica permite manejar cualquier LED con un struct de configuración, sin necesidad de un handle para suspenderla
void genericLedTask(void *pvParameters) {
  LedConfig_t *cfg = (LedConfig_t *) pvParameters;

  // Bucle infinito de la tarea
  for (;;) {
    taskENTER_CRITICAL(); // Sección crítica para incrementar el contador de ciclos de la tarea
    (*(cfg->contador))++; // Incremento del contador de ciclos de la tarea
    taskEXIT_CRITICAL(); // Fin de la sección cirtica

    digitalWrite(cfg->pin, !digitalRead(cfg->pin)); // Toggle del LED correspondiente
    vTaskDelay(pdMS_TO_TICKS(cfg->periodoMs)); // Bloqueo de la tarea durante el periodo configuardo en el struct, con 250 para RED y 500 para YELL
  }
}

// Esta es la func dedicada para el LED azul, sin struct de configuración ni handle, con prioridad 1 y periodo de 300 ms
void blueDedicatedTask(void *pvParameters) {
  (void) pvParameters; // Aqui puse el (void) para evitar el warning de variable no usada, ya que no se requiere struct ni handle para esta tarea

  // Bucle infinito de la tarea
  for (;;) {
    taskENTER_CRITICAL(); // Sección crítica para incrementar el contador de ciclos de la tarea
    BlueProfiler++; // Incremento del contador de ciclos de la tarea
    taskEXIT_CRITICAL(); // Fin de la sección cirtica

    digitalWrite(BLUE, !digitalRead(BLUE)); // Toggle del LED azul
    vTaskDelay(pdMS_TO_TICKS(300)); // Bloqueo de la tarea durante 300 ms
  }
}

// Aqui se implementa la tarea monitor, que se ejecuta cada segundo y reporta el estado de las demas tareas, incluyendo contadores de ciclos
void monitorTask(void *pvParameters) {
  (void) pvParameters; // Aqui puse el (void) para evitar el warning de variable no usada, ya que no se requiere struct ni handle para esta tarea
  uint8_t segundos = 0; // Contador de segundos transcurridos desde el inicio del monitor
  bool blueSuspendido = false; // Y aqui se lleva el estado de la tarea azul, para suspenderla y reanudarla desde el monitor

  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(T_REPORTE_MS)); // Bloqueo de la tarea durante 1 segundo
    segundos++; // Aqui se incrementa el contador de segundos transcurridos desde el inicio del monitor

    // En esta parte puse una sección crítica para leer los contadores de ciclos de cada tarea, evitando que se interrumpa la lectura por otra tarea que modifique el value
    uint32_t r = leerContador(&RedProfiler);
    uint32_t a = leerContador(&YellowProfiler);
    uint32_t z = leerContador(&BlueProfiler);

    // Por otro lado, se puede leer la prioridad de cada tarea y la pila libre de cada tarea, usando las funciones de FreeRTOS
    UBaseType_t prioAmarillo = uxTaskPriorityGet(yellow_Handle);
    UBaseType_t prioAzul     = uxTaskPriorityGet(blue_Handle);
    UBaseType_t pilaAzul     = uxTaskGetStackHighWaterMark(blue_Handle);
    UBaseType_t pilaMonitor  = uxTaskGetStackHighWaterMark(NULL); // Aqui coloque NULL para obtener la pila libre de la tarea actual, que es el monitor

    // Lo que sigue es el reporte por Serial, usando F() para ahorrar RAM y no usar String, ya que es una mala práctica en FreeRTOS por lo que investigue
    Serial.print(F("t="));
    Serial.print(segundos);
    // La notacion que decidi uasr es "Ciclos R:xxx A:xxx Z:xxx | Prio(A/Z): x/x | PilaLibre(Z/Mon): x/x", 
    // donde xxx son los contadores de ciclos de cada tarea, x/x son las prioridades de las tareas y x/x son las pilas libres de cada tarea
    Serial.print(F("s | Ciclos R:"));
    Serial.print(r);
    // R significa Rojo, Y significa Amarillo y B significa Azul, para que sea mas facil de leer el reporte por Serial
    Serial.print(F(" Y:"));
    Serial.print(a);
    Serial.print(F(" B:"));
    Serial.print(z);
    Serial.print(F(" | Prio(Y/B): "));
    Serial.print(prioAmarillo);
    Serial.print(F("/"));
    Serial.print(prioAzul);
    // Mon significa Monitor, que es la tarea que esta ejecutando este reporte por Serial
    Serial.print(F(" | PilaLibre(B/Mon): "));
    Serial.print(pilaAzul);
    Serial.print(F("/"));
    Serial.println(pilaMonitor);

    // suspender a los 5 s y reanudar a los 10 s
    if (segundos == 5 && !blueSuspendido) {
      Serial.println(F(">> Suspendiendo tarea del LED azul mediante blue_Handle..."));
      vTaskSuspend(blue_Handle);
      blueSuspendido = true;
    } else if (segundos == 10 && blueSuspendido) {
      Serial.println(F(">> Reanudando tarea del LED azul mediante vTaskResume()..."));
      vTaskResume(blue_Handle);
      blueSuspendido = false;
    }
  }
}

void setup() {
  Serial.begin(9600);
  pinMode(RED, OUTPUT);
  pinMode(YELLOW, OUTPUT);
  pinMode(BLUE, OUTPUT);

  // Función genérica + struct en pvParameters + sin handle (NULL) + prioridad 1
  if (xTaskCreate(genericLedTask, "RED_GEN", WORKER_STACK, (void *)&cfgRed, 1, NULL) != pdPASS)
    Serial.println(F("Error al crear la función genérica RED_GEN"));

  // Misma función genérica + otro struct + prioridad 2 + con handle
  if (xTaskCreate(genericLedTask, "YEL_GEN", WORKER_STACK, (void *)&cfgYellow, 2, &yellow_Handle) != pdPASS)
    Serial.println(F("Error al crear la función genérica YEL_GEN"));

  // Función dedicada + pvParameters NULL + prioridad 1 + con handle
  if (xTaskCreate(blueDedicatedTask, "BLU_DED", WORKER_STACK, NULL, 1, &blue_Handle) != pdPASS)
    Serial.println(F("Error al crear la función dedicada BLU_DED"));

  // Pila ampliada + prioridad máxima (3) para el Monitor
  if (xTaskCreate(monitorTask, "MONITOR", MONITOR_STACK, NULL, 3, &monitor_Handle) != pdPASS)
    Serial.println(F("Error al crear MONITOR"));

  Serial.println(F("Tareas creadas correctamente (pdPASS). Iniciando planificador..."));
}

void loop() {
  // Ejecucion en la tarea Idle con prioridad 0 cuando las tareas se bloquean
}