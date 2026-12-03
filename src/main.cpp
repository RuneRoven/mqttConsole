#include "cmd.hpp"
#include "data.hpp"
#include "mqtt.hpp"
#include "ui.hpp"
#include <mqtt/client.h>
#include <thread>

int main() {
  cmd::CommandQueue uiToMqttQueue;
  cmd::CommandQueue mqttToUiQueue;
  SharedData shared;
  MqttClient mqttClient(uiToMqttQueue, mqttToUiQueue, shared);
  ui::UI mqttUi(uiToMqttQueue, mqttToUiQueue, shared, mqttClient.cpuMeter);
  std::thread mqttThread([&mqttClient] { mqttClient.run(); });
  std::thread uiThread([&mqttUi] { mqttUi.run(); });
  uiThread.join();
  mqttThread.join();
  return 0;
}
