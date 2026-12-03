#pragma once
#include "cmd.hpp"
#include "data.hpp"
#include "json.hpp"
#include "metrics.hpp"
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <mqtt/client.h>
#include <sstream>
#include <string>
#include <vector>

class MqttClient {
public:
  MqttClient(cmd::CommandQueue &uiToMqttQueue, cmd::CommandQueue &mqttToUiQueue,
             SharedData &sharedData);
  ~MqttClient();
  void run();
  ThreadCpuMeter cpuMeter{};

private:
  enum ConnOpts : std::uint8_t {
    KeepAliveInterval = 30,
    ReconnectInterval = 2,
    ReconnectDuration = 30,
  };
  static constexpr std::int64_t MqttSleep = 50;

  bool connect(std::string &errorMessage);
  void disconnect();
  //  static std::string timestamp();

  // void messageArrived(const std::string& topic, const std::string& payload);
  // void publish(const std::string& topic, const std::string& payload);
  // void subscribe(const std::string& topic);
  // void set_callback(mqtt::callback& cb);
  void createClient();
  struct Callback : public virtual mqtt::callback {
    SharedData &shared;

    Callback(SharedData &sharedData) : shared(sharedData) {}
    void message_arrived(mqtt::const_message_ptr msg) override {
      shared.update(msg->get_topic(), msg->to_string(),
                    std::chrono::system_clock::now());
    };
  };

  struct ClientConfig {
    std::string server{"tcp://localhost"};
    std::string port{"1883"};
    std::string clientId{"mqtterm"};
    std::string username;
    std::string password;
    std::vector<std::string> topics{std::string("#")};
    static ClientConfig loadFromFile(const std::string &path) {
      ClientConfig cfg;
      std::ifstream ifs(path);
      if (!ifs.is_open())
        return cfg;
      // Read the whole file into a string — parseJsonValue takes a
      // string_view of already-loaded text, not a stream.
      std::stringstream buffer;
      buffer << ifs.rdbuf();
      std::string content = buffer.str();

      auto parsed = json::parseJsonValue(content);
      if (!parsed || !parsed->isObject()) {
        std::cerr << "Failed to parse config '" << path
                  << "'. Using defaults.\n";
        return cfg;
      }
      const json::JsonValue &jsonObject = *parsed;
      try {
        if (jsonObject.contains("server"))
          cfg.server = jsonObject.at("server").get<std::string>();
        if (jsonObject.contains("clientId"))
          cfg.clientId = jsonObject.at("clientId").get<std::string>();
        if (jsonObject.contains("port"))
          cfg.port = jsonObject.at("port").get<std::string>();
        if (jsonObject.contains("username"))
          cfg.username = jsonObject.at("username").get<std::string>();
        if (jsonObject.contains("password"))
          cfg.password = jsonObject.at("password").get<std::string>();
        if (jsonObject.contains("topics") &&
            jsonObject.at("topics").isArray()) {
          cfg.topics = jsonObject.at("topics").get<std::vector<std::string>>();
        }
      } catch (const std::exception &e) {
        std::cerr << "Failed to parse config '" << path << "': " << e.what()
                  << "\nUsing defaults.\n";
      }
      return cfg;
    }
    bool saveToFile(const std::string &path) const {
      std::map<std::string, json::JsonValue> obj;
      obj["server"] = json::JsonValue(server);
      obj["port"] = json::JsonValue(port);
      obj["clientId"] = json::JsonValue(clientId);
      obj["username"] = json::JsonValue(username);
      obj["password"] = json::JsonValue(password);

      std::vector<json::JsonValue> topicArr;
      topicArr.reserve(topics.size());
      for (const auto &topic : topics) {
        topicArr.emplace_back(topic);
      }
      obj["topics"] = json::JsonValue(std::move(topicArr));

      std::ofstream ofs(path);
      if (!ofs.is_open()) {
        return false;
      }
      ofs << json::JsonValue(std::move(obj)).dump(2) << '\n';
      return ofs.good();
    }
  };
  ClientConfig m_cfg;
  mqtt::connect_options m_connOpts;
  bool m_running{false};
  bool m_connected{false};
  bool m_cfgChanged{false};
  cmd::CommandQueue &m_uiToMqttQueue;
  cmd::CommandQueue &m_mqttToUiQueue;
  std::unique_ptr<mqtt::client> m_client;
  SharedData &m_sharedData;
  Callback m_callback;
};
