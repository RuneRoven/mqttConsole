#include "mqtt.hpp"
#include <chrono>
#include <cmd.hpp>
#include <cstdio>
#include <ctime>
#include <mqtt/client.h>

MqttClient::MqttClient(cmd::CommandQueue &uiToMqttQueue,
                       cmd::CommandQueue &mqttToUiQueue, SharedData &sharedData)
    : m_uiToMqttQueue(uiToMqttQueue), m_mqttToUiQueue(mqttToUiQueue),
      m_sharedData(sharedData), m_callback(m_sharedData) {
  m_cfg = ClientConfig::loadFromFile("client_config.json");
  createClient();
}
MqttClient::~MqttClient() {
  if (m_connected) {
    MqttClient::disconnect();
  }
}
void MqttClient::createClient() {
  cmd::Command cmdSend;
  m_client = std::make_unique<mqtt::client>(m_cfg.server + ":" + m_cfg.port,
                                            m_cfg.clientId);
  m_client->set_callback(m_callback);
  m_connOpts = mqtt::connect_options_builder::v3()
                   .keep_alive_interval(
                       std::chrono::seconds(ConnOpts::KeepAliveInterval))
                   .automatic_reconnect(
                       std::chrono::seconds(ConnOpts::ReconnectInterval),
                       std::chrono::seconds(ConnOpts::ReconnectDuration))
                   .clean_session(false)
                   .finalize();
  if (!m_cfg.username.empty())
    m_connOpts.set_user_name(m_cfg.username);
  if (!m_cfg.password.empty())
    m_connOpts.set_password(m_cfg.password);

  m_mqttToUiQueue.send(cmd::CmdType::CfgServer, m_cfg.server);
  m_mqttToUiQueue.send(cmd::CmdType::CfgPort, m_cfg.port);
  m_mqttToUiQueue.send(cmd::CmdType::CfgClientId, m_cfg.clientId);
  m_mqttToUiQueue.send(cmd::CmdType::CfgUser, m_cfg.username);
  m_mqttToUiQueue.send(cmd::CmdType::CfgPass, m_cfg.password);
}

void MqttClient::run() {
  m_running = true;
  while (m_running) { // Or until a "quit" command
    cmd::Command cmd;
    if (m_uiToMqttQueue.tryPop(cmd)) {
      // Publish the command via MQTT
      std::string errorMessage;
      switch (cmd.type) {
      case cmd::CmdType::CmdConnect:
        if (m_cfgChanged) {
          m_client.reset();
          m_cfgChanged = false;
          createClient();
        }

        if (MqttClient::connect(errorMessage)) {
          m_mqttToUiQueue.send(cmd::CmdType::StatusConnected);
        } else {
          m_mqttToUiQueue.send(cmd::CmdType::StatusFailed,
                               std::move(errorMessage));
        }
        break;
      case cmd::CmdType::CmdDisconnect:
        MqttClient::disconnect();
        break;
      case cmd::CmdType::CmdSave:
        m_cfg.saveToFile("client_config.json");
        break;
      case cmd::CmdType::CmdQuit:
        MqttClient::disconnect();
        m_running = false;
        break;
      case cmd::CmdType::CfgServer:
        m_cfgChanged = true;
        m_cfg.server = std::get<std::string>(cmd.payload);
        break;
      case cmd::CmdType::CfgPort:
        m_cfgChanged = true;
        m_cfg.port = std::get<std::string>(cmd.payload);
        break;
      case cmd::CmdType::CfgClientId:
        m_cfgChanged = true;
        m_cfg.clientId = std::get<std::string>(cmd.payload);
        break;
      case cmd::CmdType::CfgUser:
        m_cfgChanged = true;
        m_cfg.username = std::get<std::string>(cmd.payload);
        break;
      case cmd::CmdType::CfgPass:
        m_cfgChanged = true;
        m_cfg.password = std::get<std::string>(cmd.payload);
        break;
      default:
        break;
      }
    }
    cpuMeter.tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(MqttSleep));
  }
}
bool MqttClient::connect(std::string &errorMessage) {
  try {
    mqtt::connect_response rsp = m_client->connect(m_connOpts);
    if (m_client->is_connected()) {
      m_connected = true;
      try {
        m_client->subscribe("#", 1);
      } catch (const mqtt::exception &exc) {
        errorMessage = exc.what();
        m_connected = false;
        return false;
      }
      return true;
    }

    // Explicitly set errorMessage if is_connected() is false
    errorMessage = "Broker refused connection (not connected)";
    m_connected = false;
    return false;

  } catch (const std::exception
               &exc) { // Catches mqtt::exception and any std::exception
    errorMessage = exc.what();
    m_connected = false;
    return false;
  }
}

void MqttClient::disconnect() {
  if (m_client->is_connected()) {
    m_client->disconnect();
  }
  m_connected = false;
  m_mqttToUiQueue.send(cmd::CmdType::StatusDisconnected);
}
