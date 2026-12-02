#include "serial_input.h"
#include "text_command.h"

// Fase 6: parsing perintah dipindah ke text_command.cpp (dipakai bersama dengan MQTT)

void InputSerialTask(void * pvParameters){
  TickType_t prevWakeTime = xTaskGetTickCount();
  const TickType_t interval = pdMS_TO_TICKS(100);

  Serial.println("[InputSerialTask] Command: " TEXT_COMMAND_HELP);

  while(true){
    if(Serial.available()){
      String line = Serial.readStringUntil('\n');
      handleTextCommand(line, "Serial");
    }
    vTaskDelayUntil(&prevWakeTime, interval);
  }
}
