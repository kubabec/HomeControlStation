#include <os/app/http/httpserver.hpp>
#include "os/Logger.hpp"

/**
 * @file src/os/app/http/requestCallbacks/asyncHandlers.cpp
 * @brief HTTP server implementation and request callbacks for the Home Control Station.
 */


void HomeLightHttpServer::parameterizedHandler_newSetupJson(String &request, WiFiClient &client)
{
  const bool success = std::any_cast<DeviceConfigManipulationAPI>(DataContainer::getSignalValue(SIG_SET_DEVICES_CONFIG_VIA_JSON)).setDeviceCfgViaJson(request);
  client.println(success ? "HTTP/1.1 200 OK" : "HTTP/1.1 400 Bad Request");
  client.println("Content-Type: application/json");
  client.println("Connection: close");
  client.println();
  client.println(success ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Invalid configuration or conflicting GPIO or UART resources. Check device settings and pins.\"}");
  client.stop();
}

void HomeLightHttpServer::parameterizedHandler_deviceSwitch(String &request, WiFiClient &client)
{
  pos1 = request.indexOf("stDvstte");
  pos2 = request.indexOf("state");
  pos3 = request.indexOf("&");
  String devId = request.substring(pos1 + 8, pos2);
  String state = request.substring(pos2 + 5, pos3);
  uint8_t deviceId = devId.toInt();
  uint8_t deviceState = state.toInt();

  uint8_t parameters[4];
  parameters[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = deviceId; /* idx 0 */
  parameters[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_1; /* idx 1 */
  parameters[SERVICE_NAME_INDEX] = DEVSERVICE_STATE_SWITCH;       /* idx 2 */
  parameters[3] = deviceState;                                    /* idx 3 */

  HTTPAsyncRequestHandler::createRequest(
      ASYNC_TYPE_DEVICE_SERVICE_CALL,
      parameters,
      4);

  Logger::log("Async request processing started ");
  /* Request will be processed in next cycle of the HttpServer */
}

void HomeLightHttpServer::parameterizedHandler_loadDeviceConfiguration(String &request, WiFiClient &client)
{
  Logger::log("Loading configuration from file request ...");

  escapeSpecialCharsInJson(request);
  request.replace("loaddeicvcfg&", "");

  // Logger::log(request);

  JsonDocument doc;
  DeserializationError success = deserializeJson(doc, request.c_str());
  UserInterfaceNotification notification;

  if (success == DeserializationError::Code::Ok)
  {
    Logger::log("Json deserialized successfully");
    bool loadingFailure = false;
    loadingFailure |= std::any_cast<DeviceConfigManipulationAPI>(DataContainer::getSignalValue(SIG_SET_CONFIG_VIA_JSON_STRING)).loadConfigFromFile(doc);

    loadingFailure |= std::any_cast<DeviceConfigManipulationAPI>(DataContainer::getSignalValue(SIG_SET_DEVICES_CONFIG_VIA_JSON)).loadConfigFromFile(doc);

    loadingFailure |= std::any_cast<DeviceConfigManipulationAPI>(DataContainer::getSignalValue(CBK_GET_ROOMS_CFG_JSON)).loadConfigFromFile(doc);

    notification.title = "New configuration loaded";
    notification.type = UserInterfaceNotification::INFO;
    notification.body = "Config file loaded successfully. Device will be restarted.";
    HTTPAsyncRequestHandler::createRequest(ASYNC_REDIRECT_TO_MAIN_PAGE, nullptr, 0);
  }
  else
  {

    Logger::log("Json file loading error");
    notification.title = "Config file loading failure";
    notification.type = UserInterfaceNotification::ERROR;
    notification.body = "Problem occurred with configuration file loading.";
  }

  std::any_cast<UINotificationsControlAPI>(DataContainer::getSignalValue(SIG_UI_NOTIFICATIONS_CONTROL)).createNotification(notification);

  /* successfully loaded */
  if (notification.type == UserInterfaceNotification::INFO)
  {
    std::any_cast<ResetDeviceCallback>(DataContainer::getSignalValue(CBK_RESET_DEVICE))(
        1000, RestartReason::ConfigImport);
  }
}

void HomeLightHttpServer::parameterizedHandler_setAdvancedControls(String &request, WiFiClient &client)
{
  const auto reject = [&client](const char *status) {
    client.println(status);
    client.println("Content-Type: application/json");
    client.println("Connection: close");
    client.println();
    client.println("{\"ok\":false}");
    client.stop();
  };
  if (request.startsWith("/"))
    request.remove(0, 1);
  const String prefix = "setAdvancedControls&";
  if (!request.startsWith(prefix))
  {
    reject("HTTP/1.1 400 Bad Request");
    return;
  }
  request.remove(0, prefix.length());
  escapeSpecialCharsInJson(request);

  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, request.c_str());
  if (error != DeserializationError::Code::Ok || !doc["devId"].is<uint16_t>() || !doc["payload"].is<JsonArray>())
  {
    reject("HTTP/1.1 400 Bad Request");
    return;
  }

  const uint16_t deviceId = doc["devId"].as<uint16_t>();
  const auto action = doc["additionalParam"];
  if (deviceId > 255 || (!action.isNull() && !action.is<uint8_t>()))
  {
    reject("HTTP/1.1 400 Bad Request");
    return;
  }
  const uint8_t additionalParam = action | static_cast<uint8_t>(255);

  const JsonArray payload = doc["payload"].as<JsonArray>();
  if (payload.size() >= MAX_PARAM_LENGTH_FOR_ASYNC_REQUEST - DYNAMIC_REQUEST_START_OF_DATA_IDX)
  {
    reject("HTTP/1.1 400 Bad Request");
    return;
  }
  const uint16_t payloadSize = payload.size();
  const uint16_t requestSize = DYNAMIC_REQUEST_START_OF_DATA_IDX + payloadSize;

  uint8_t *memory = static_cast<uint8_t *>(calloc(requestSize, sizeof(uint8_t)));
  if (memory == nullptr)
  {
    reject("HTTP/1.1 503 Service Unavailable");
    return;
  }

  memory[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_3;
  memory[SERVICE_NAME_INDEX] = DEVSERVICE_SET_ADVANCED_CONTROLS;
  memory[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = static_cast<uint8_t>(deviceId);
  memcpy(memory + DYNAMIC_REQUEST_MEMORY_LENGTH_IDX, &payloadSize, sizeof(payloadSize));
  memory[DYNAMIC_REQUEST_DIRECTION_IDX] = e_IN_to_DEVICE;
  memory[DYNAMIC_REQUEST_ADDITIONAL_PARAM_IDX] = static_cast<uint8_t>(additionalParam);
  for (uint16_t index = 0; index < payloadSize; ++index)
  {
    const int value = payload[index].as<int>();
    if (!payload[index].is<int>() || value < 0 || value > 255)
    {
      free(memory);
      reject("HTTP/1.1 400 Bad Request");
      return;
    }
    memory[DYNAMIC_REQUEST_START_OF_DATA_IDX + index] = static_cast<uint8_t>(value);
  }

  const auto result = HTTPAsyncRequestHandler::createRequest(ASYNC_SET_ADVANCED_CONTROLS, memory, requestSize);
  free(memory);
  if (result != e_HTTP_OK)
    reject("HTTP/1.1 503 Service Unavailable");
}

void HomeLightHttpServer::parameterizedHandler_roomStateChange(String &request, WiFiClient &client)
{
  escapeSpecialCharsInJson(request);
  request.replace("stRmChng&", "");

  Logger::log(request);

  JsonDocument doc;
  DeserializationError success = deserializeJson(doc, request.c_str());
  if (success == DeserializationError::Code::Ok)
  {
    String roomIdStr = doc["roomId"];
    String stateStr = doc["state"];

    if (roomIdStr != "null" && stateStr != "null")
    {
      uint8_t roomId = 255;
      // Try to find roomId in the mapping;
      for (auto &room : roomNamesMapping)
      {
        if (room.second == roomIdStr)
        {
          roomId = room.first;
          break;
        }
      }

      // Name not found in mapping - use the string as roomId
      if (roomId == 255)
      {
        roomId = roomIdStr.toInt();
      }

      // Logger::log("Room state change requested.");
      uint8_t parameters[4];
      parameters[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = roomId;   /* idx 0 */
      parameters[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_1; /* idx 1 */
      parameters[SERVICE_NAME_INDEX] = DEVSERVICE_ROOM_STATE_CHANGE;  /* idx 2 */
      parameters[3] = stateStr == "true" ? 1 : 0;                     /* idx 3 */

      HTTPAsyncRequestHandler::createRequest(
          ASYNC_TYPE_DEVICE_SERVICE_CALL,
          parameters,
          4);
    }
  }
  else
  {
    Logger::log("Error with JSON parsing");
  }
}


void HomeLightHttpServer::parameterizedHandler_roomToggle(String& request, WiFiClient& client)
{
  escapeSpecialCharsInJson(request);
  request.replace("roomToggle&", "");

  Logger::log(request);

  JsonDocument doc;
  DeserializationError success = deserializeJson(doc, request.c_str());
  if (success == DeserializationError::Code::Ok)
  {
    String roomIdStr = doc["roomId"];

    if (roomIdStr != "null")
    {
      uint8_t roomId = 255;
      // Try to find roomId in the mapping;
      for (auto &room : roomNamesMapping)
      {
        if (room.second == roomIdStr)
        {
          roomId = room.first;
          break;
        }
      }

      // Name not found in mapping - use the string as roomId
      if (roomId == 255)
      {
        roomId = roomIdStr.toInt();
      }

      // Need to evaluate toggle value
      std::vector<DeviceDescription> devicesCollection = 
            std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));
      bool toggleValue = true;
      
      for(auto& device : devicesCollection)
      {
        if(device.roomId == roomId && (device.isEnabled == 1)) // compare to 1 as non-disablabe will return 2 or 3
        {
          toggleValue = false; // at least one device is ON, so we need to turn it OFF
          break;
        }
      }

      Logger::log("Room state change requested.");
      uint8_t parameters[4];
      parameters[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = roomId;   /* idx 0 */
      parameters[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_1; /* idx 1 */
      parameters[SERVICE_NAME_INDEX] = DEVSERVICE_ROOM_STATE_CHANGE;  /* idx 2 */
      parameters[3] = toggleValue;                     /* idx 3 */

      HTTPAsyncRequestHandler::createRequest(
          ASYNC_TYPE_DEVICE_SERVICE_CALL,
          parameters,
          4);
    }
  }
  else
  {
    Logger::log("Error with JSON parsing");
  }
}

void HomeLightHttpServer::parameterizedHandler_segmentStateSwitch(String &request, WiFiClient &client)
{
  escapeSpecialCharsInJson(request);
  request.replace("segSwtch&", "");

  JsonDocument doc;
  DeserializationError success = deserializeJson(doc, request.c_str());
  if (success == DeserializationError::Code::Ok)
  {
    String devIdStr = doc["devId"];
    String segmentIdStr = doc["seg"];
    String stateStr = doc["state"];

    if (devIdStr != "null" && segmentIdStr != "null" && stateStr != "null")
    {
      uint8_t parameters[3 + sizeof(ServiceParameters_set1)];
      ServiceParameters_set1 params;
      params.a = segmentIdStr.toInt();
      params.b = (stateStr == "true" || stateStr.toInt() == 1) ? 1 : 0;      // 1 for ON, 0 for OFF
      parameters[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = devIdStr.toInt(); /* idx 0 */
      parameters[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_1;         /* idx 1 */
      parameters[SERVICE_NAME_INDEX] = DEVSERVICE_SEGMENT_STATE_SWITCH;       /* idx 2 */
      memcpy(&parameters[3], &params, sizeof(ServiceParameters_set1));

      HTTPAsyncRequestHandler::createRequest(
          ASYNC_TYPE_DEVICE_SERVICE_CALL,
          parameters,
          3 + sizeof(ServiceParameters_set1));
    }
  }
}

void HomeLightHttpServer::parameterizedHandler_ledsLiveSwitch(String &request, WiFiClient &client)
{
  escapeSpecialCharsInJson(request);
  request.replace("ledsLiveSwtch&", "");

  JsonDocument doc;
  DeserializationError success = deserializeJson(doc, request.c_str());
  if (success == DeserializationError::Code::Ok)
  {
    String devIdStr = doc["devId"];
    String state = doc["state"];
    String segmentStr = doc["seg"];

    if (devIdStr != "null" && state != "null")
    {
      ServiceParameters_set1 params;
      params.a = state.toInt() ? state.toInt() : 0;
      params.b = (segmentStr != "null") ? segmentStr.toInt() : 0xFF; /* 0xFF - all segments */
      uint8_t parameters[3 + sizeof(ServiceParameters_set1)];
      parameters[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = devIdStr.toInt(); /* idx 0 */
      parameters[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_1;  /* idx 1 */
      parameters[SERVICE_NAME_INDEX] = DEVSERVICE_LIVE_ANIMATION;             /* idx 2 */
      memcpy(&parameters[3], &params, sizeof(ServiceParameters_set1));

      HTTPAsyncRequestHandler::createRequest(
          ASYNC_TYPE_DEVICE_SERVICE_CALL,
          parameters,
          3 + sizeof(ServiceParameters_set1));
    }
  }
}

void HomeLightHttpServer::parameterizedHandler_getHash(String &request, WiFiClient &client)
{
    HTTPAsyncRequestHandler::createRequest(ASYNC_GET_HASH, nullptr, 0);
}

void HomeLightHttpServer::parameterizedHandler_getExtendedControls(String &request, WiFiClient &client)
{
  Logger::log("Extended controls requested");
  escapeSpecialCharsInJson(request);
  request.replace("/getExtendedControls&", "");

  Logger::log(request);

  JsonDocument doc;
  DeserializationError success = deserializeJson(doc, request.c_str());
  if (success == DeserializationError::Code::Ok)
  {
    String deviceIdStr = doc["devId"];
    if (deviceIdStr != "null")
    {
      uint16_t deviceId = deviceIdStr.toInt();
      Logger::log("Advanced controls requested.");
      HTTPAsyncRequestHandler::createRequest(
          ASYNC_GET_ADVANCED_CONTROLS,
          (uint8_t *)&deviceId,
          sizeof(deviceId));
    }
  }
}

void HomeLightHttpServer::parameterizedHandler_downloadDeviceConfiguration(String &request, WiFiClient &client)
{

  HTTPAsyncRequestHandler::createRequest(
      ASYNC_DOWNLOAD_CONFIGURATION,
      nullptr,
      0);

  Logger::log("Device configuration download requested ...");
  /* Request will be processed in next cycle of the HttpServer */
}

void HomeLightHttpServer::parameterizedHandler_deviceBrightnessChange(String &request, WiFiClient &client)
{
  pos1 = request.indexOf("chngdvbr"); // Wyszukuje pozycję, na której występuje ciąg znaków 'bri' w nagłówku.
  pos2 = request.indexOf("DEV");      // Wyszukuje pozycję, na której występuje ciąg znaków 'DEV' w nagłówku.
  pos3 = request.indexOf("&");        // Wyszukuje pozycję, na której występuje ciąg znaków '&' w nagłówku.
  String brightnessString = request.substring(pos1 + 8, pos2);
  String idDeviceString = request.substring(pos2 + 3, pos3);

  uint8_t newbrightness = brightnessString.toInt();
  uint8_t idString = idDeviceString.toInt();

  uint8_t parameters[4];
  parameters[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = idString; /* idx 0 */
  parameters[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_1; /* idx 1 */
  parameters[SERVICE_NAME_INDEX] = DEVSERVICE_BRIGHTNESS_CHANGE;  /* idx 2 */
  parameters[3] = newbrightness;                                  /* idx 3 */

  HTTPAsyncRequestHandler::createRequest(
      ASYNC_TYPE_DEVICE_SERVICE_CALL,
      parameters,
      4);
}

void HomeLightHttpServer::parameterizedHandler_warmColdTemperatureChange(String &request, WiFiClient &client)
{
  const int start = request.indexOf("chngwctm");
  const int device = request.indexOf("DEV", start);
  const int end = request.indexOf("&", device);
  const int temperature = request.substring(start + 8, device).toInt();
  const int id = request.substring(device + 3, end).toInt();
  if (start < 0 || device < 0 || end < 0 || temperature < 0 || temperature > 100 || id < 1 || id > 255)
  {
    Logger::log("Invalid WarmColdLedStrip temperature request");
    client.println("HTTP/1.1 400 Bad Request");
    client.println("Content-Type: application/json");
    client.println("Connection: close");
    client.println();
    client.println("{\"error\":\"Invalid temperature request\"}");
    client.stop();
    return;
  }
  uint8_t parameters[4];
  parameters[DEVICE_ID_IN_ASYNC_REQUEST_SERVICE_CALL] = static_cast<uint8_t>(id);
  parameters[SERVICE_OVERLOADING_FUNCTION_INDEX] = serviceCall_1;
  parameters[SERVICE_NAME_INDEX] = DEVSERVICE_WARMCOLD_TEMP_CHANGE;
  parameters[3] = static_cast<uint8_t>(temperature);
  HTTPAsyncRequestHandler::createRequest(ASYNC_TYPE_DEVICE_SERVICE_CALL, parameters, sizeof(parameters));
}

void HomeLightHttpServer::constantHandler_asyncGetPageContent(String &request, WiFiClient &client)
{
  HTTPAsyncRequestHandler::createRequest(ASYNC_GET_PAGE_CONTENT, nullptr, 0);
}

void HomeLightHttpServer::constantHandler_asyncGetNotifications(String &request, WiFiClient &client)
{
  HTTPAsyncRequestHandler::createRequest(ASYNC_GET_NOTIFICATION_LIST, nullptr, 0);
}
