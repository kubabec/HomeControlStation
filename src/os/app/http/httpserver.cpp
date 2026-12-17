#include <os/app/http/HttpServer.hpp>
#include <Regexp.h>
#include <ArduinoJson.h>
#include "os/app/http/ConfigPageHttp.h"
#include "os/app/http/PageHead.h"
#include "os/app/http/Style.h"
#include "os/app/http/JavaScript.h"
#include "os/app/http/tempGauge/tempGaugeJS.h"
#include "os/app/http/tempGauge/tempGaugeCSS.h"
#include "os/app/http/renderRoomsJS.h"
#if __has_include("generated/GeneratedDeviceConfigWidgets.hpp")
#include "generated/GeneratedDeviceConfigWidgets.hpp"
#else
#include "devices/fallback/DeviceConfigWidgets.hpp"
#endif
#include "generated/GeneratedDeviceRegistry.hpp"
#include "os/app/config/ExtendedMemoryManager.hpp"
#include "build_info.h"
#include "os/Logger.hpp"
#include "os/drivers/softwareupdater.hpp"
#include "os/app/config/credentialsrollout.hpp"

/**
 * @file src/os/app/http/httpserver.cpp
 * @brief HTTP server implementation and request callbacks for the Home Control Station.
 */



WiFiServer HomeLightHttpServer::server(80);
WiFiClient client;
HomeLightHttpServer::HttpServerNvmMetadata HomeLightHttpServer::nvmMetadata;
String HomeLightHttpServer::header = "";
unsigned long HomeLightHttpServer::currentTime = 0;
unsigned long HomeLightHttpServer::previousTime = 0;
const long HomeLightHttpServer::timeoutTime = 2000;
int HomeLightHttpServer::pos1= 100;
int HomeLightHttpServer::pos2 = 150; 
int HomeLightHttpServer::pos3 = 150;
SecurityAccessLevelType HomeLightHttpServer::secAccessLevel = e_ACCESS_LEVEL_NONE;

std::vector<DeviceDescription> HomeLightHttpServer::descriptionVector;
std::map<uint8_t, std::vector<DeviceDescription*>> HomeLightHttpServer::deviceToRoomMappingList;
std::map<uint8_t, String> HomeLightHttpServer::roomNamesMapping;
String HomeLightHttpServer::ipAddressString;



const char* labelStart = "<label>";
const char* labelEnd = "</label>";

std::vector<String> constantRequests = {
  "", /* Main page with no parameter */
  "config",
  "resetDevice",
  "localDevices",
  "roomAssignment",
  "masseraseviahttp",
  "asyncRequestTest",
  "networkInspection",
  "displayDevices",
  "sysDetails",
  "digBtn",
  "unmappedEvents",
  "enablingConditions",
  "rtcEvents",
  "softwareUpdate",
  "softwareUpdateVersions",
  "softwareUpdateStatus",
  "softwareUpdateRestart"
};

std::vector<String> parameterizedRequests = {
  "newCfgApply",
  "roomMappingApply",
  "passwordApply",
  "ledStripColor",
  "ledColor",
  "newDigEvntTab",
  "saveEnablingConditions",
  "saveDayTime",
  "saveRtcEvents",
  "softwareUpdateInstall"
};

std::vector<String> parameterizedAsyncRequests = {
  "stDvstte",
  "chngdvbr",
  "chngwctm",
  "getPageContent",
  "getNotifications",
  "lclSetupJson",
  "dwlddevcfg",
  "loaddeicvcfg",
  "getExtendedControls",
  "setAdvancedControls",
  "stRmChng",
  "segSwtch",
  "ledsLiveSwtch",
  "getHash",
  "roomToggle"
};


std::vector<std::pair<std::function<void(WiFiClient&)>, SecurityAccessLevelType>> constantRequestHandlers = {
  {HomeLightHttpServer::constantHandler_mainPage, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::constantHandler_configPage, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_resetDevice, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_devicesSetup, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_roomAssignment, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_massErase, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_asyncTest, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::constantHandler_networkInspecion, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_displayDevices, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_systemDetails, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_digitalEvents, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_unmappedEvents, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_enablingConditions, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_rtcEvents, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_softwareUpdatePage, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_softwareUpdateVersions, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_softwareUpdateStatus, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::constantHandler_softwareUpdateRestart, e_ACCESS_LEVEL_SERVICE_MODE}
};

std::vector<std::pair<std::function<void(String&, WiFiClient&)>, SecurityAccessLevelType>> parameterizedRequestHandlers = {
  {HomeLightHttpServer::parameterizedHandler_newConfigApply, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_roomNameMappingApply, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_passwordApply, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_ledStripColor, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_ledColor, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_newDigEvntTab, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_enablingConditions, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_dayTimeConfig, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_rtcEvents, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_softwareUpdateInstall, e_ACCESS_LEVEL_SERVICE_MODE},
};

std::vector<std::pair<std::function<void(String&, WiFiClient&)>, SecurityAccessLevelType>> parameterizedAsyncRequestHandlers = {
  {HomeLightHttpServer::parameterizedHandler_deviceSwitch, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_deviceBrightnessChange, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_warmColdTemperatureChange, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::constantHandler_asyncGetPageContent, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::constantHandler_asyncGetNotifications, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_newSetupJson, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_downloadDeviceConfiguration, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_loadDeviceConfiguration, e_ACCESS_LEVEL_SERVICE_MODE},
  {HomeLightHttpServer::parameterizedHandler_getExtendedControls, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_setAdvancedControls, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_roomStateChange, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_segmentStateSwitch, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_ledsLiveSwitch, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_getHash, e_ACCESS_LEVEL_NONE},
  {HomeLightHttpServer::parameterizedHandler_roomToggle, e_ACCESS_LEVEL_NONE}
};

void HomeLightHttpServer::escapeSpecialCharsInJson(String& json)
{
  json.replace("%7B", "{");
  json.replace("%22", "\"");
  json.replace("%7D", "}");
  json.replace("%20", " ");
}

void HomeLightHttpServer::cyclic()
{
  HTTPAsyncRequestHandler::mainFunction();
  /* Synchronous processing is only allowed when async request is not under processing */
  if(HTTPAsyncRequestHandler::getProcessingState() == ASYNC_NO_REQUEST){
    handleClientRequest();
  }else 
  {
    header = "";

    if(HTTPAsyncRequestHandler::getProcessingState() == ASYNC_REQUEST_COMPLETED){
      String jsonResponse = HTTPAsyncRequestHandler::getJsonResponse();
      // Logger::log("HTTPServer : // JSON Response: " + jsonResponse);

      if(client){
        client.println("HTTP/1.1 200 OK");
        client.println("Content-Type:application/json");
        client.println();
        client.println(jsonResponse);
        client.stop();
      }
    }
  }
}

void HomeLightHttpServer::flushNvmData()
{
  /* Write NVM data for HttpServer application */
  uint16_t sizeOfNvm = (e_BLOCK_HTTP_LAST - e_BLOCK_HTTP_FIRST + 1) * PERSISTENT_DATABLOCK_SIZE;
  /* Allocate memory for NVM data */
  uint8_t* nvmData = (uint8_t*)malloc(sizeOfNvm);
  uint8_t offset = 0;

  if(packNvmData(nvmData, sizeOfNvm)){
    for(uint8_t blockID = e_BLOCK_HTTP_FIRST; blockID <= e_BLOCK_HTTP_LAST; blockID ++)
    {
        /* call GET_NVM_DATABLOCK for current datablock to read NVM data */
        std::any_cast<std::function<bool(PersistentDatablockID, uint8_t*)>>(
            DataContainer::getSignalValue(CBK_SET_NVM_DATABLOCK)
        )(
            (PersistentDatablockID)blockID, // Datablock ID
            (uint8_t*)&nvmData[offset] // local memory buffer for datablock data
        );

        /* Shift the offset, that next datablock will be written next to previous in 'nvmData' */
        offset += PERSISTENT_DATABLOCK_SIZE;
    }
  }
  /* release heap buffer */
  free(nvmData);
}

void HomeLightHttpServer::deinit() {
  flushNvmData();
}

bool HomeLightHttpServer::packNvmData(uint8_t* nvmData, uint16_t length)
{
  bool retVal = false;
  if(nvmData != nullptr){
    nvmData[0] = 0xAB;
    nvmData[1] = (uint8_t)roomNamesMapping.size();
    for(uint8_t i = 2; i < 25; i++)
    {
      nvmData[i] = 0;
    }

    uint16_t offset = 25;
    for(auto& mapping: roomNamesMapping){
      /* safe mech */
      if(offset + 25 > length){
        break;
      }

      nvmData[offset] = mapping.first; /* room ID */
      uint8_t strArr[24] = {'\0'};
      mapping.second.toCharArray((char*)strArr, 24);
      memcpy(&nvmData[offset+1], strArr, 24);

      offset += 25;
    }

    retVal = true;
  }

  return retVal;
}

void HomeLightHttpServer::init()
{
  Logger::log("HomeLightHttpServer init ...");

  server.setTimeout(10);


  DeviceConfigManipulationAPI cfgControls = {
    .setDeviceCfgViaJson = nullptr,
    .getDeviceCfgJson = HomeLightHttpServer::getRoomsCfgJson,
    .loadConfigFromFile = HomeLightHttpServer::loadConfigFromFile
  };

  DataContainer::setSignalValue(
    CBK_GET_ROOMS_CFG_JSON, 
    static_cast<DeviceConfigManipulationAPI>(cfgControls));


  /* Read NVM data for HttpServer application */
  uint16_t sizeOfNvm = (e_BLOCK_HTTP_LAST - e_BLOCK_HTTP_FIRST + 1) * PERSISTENT_DATABLOCK_SIZE;
  /* Allocate memory for NVM data */
  uint8_t* nvmData = (uint8_t*)malloc(sizeOfNvm);
  uint8_t offset = 0;
  for(uint8_t blockID = e_BLOCK_HTTP_FIRST; blockID <= e_BLOCK_HTTP_LAST; blockID ++)
  {
      /* call GET_NVM_DATABLOCK for current datablock to read NVM data */
      std::any_cast<std::function<bool(PersistentDatablockID, uint8_t*)>>(
          DataContainer::getSignalValue(CBK_GET_NVM_DATABLOCK)
      )(
          (PersistentDatablockID)blockID, // Datablock ID
          (uint8_t*)&nvmData[offset] // local memory buffer for datablock data
      );

      /* Shift the offset, that next datablock will be written next to previous in 'nvmData' */
      offset += PERSISTENT_DATABLOCK_SIZE;
  }

  restoreNvmData(nvmData, sizeOfNvm);
  DataContainer::setSignalValue(SIG_ROOM_NAMES_MAPPING, RoomNamesMapping(roomNamesMapping));

  /* release heap buffer */
  free(nvmData);


  DataContainer::subscribe(SIG_DEVICE_COLLECTION, HomeLightHttpServer::onDeviceDescriptionChange);

  DataContainer::subscribe(SIG_SECURITY_ACCESS_LEVEL, [](std::any signal){
    if (auto p = std::any_cast<SecurityAccessLevelType>(&signal))
    {
      secAccessLevel = *p;
    }
    else
    {
    }
  });

  /* Get IP address from DataContainer to have it for further client redirections */
  DataContainer::subscribe(SIG_IP_ADDRESS_STRING, [&](std::any signal) {
    ipAddressString = std::any_cast<String>(signal);
  });
  ipAddressString = std::any_cast<String>(
    DataContainer::getSignalValue(SIG_IP_ADDRESS_STRING)
  );

  secAccessLevel = std::any_cast<SecurityAccessLevelType>(DataContainer::getSignalValue(SIG_SECURITY_ACCESS_LEVEL));

  server.setNoDelay(true);
  server.begin();
  currentTime = millis();
  //DataContainer::subscribe(CBK_DEVICE_ENABLE, "DeviceManager", ...);

  HTTPAsyncRequestHandler::init(&roomNamesMapping, &deviceToRoomMappingList);


  Logger::log("... done");
}

void HomeLightHttpServer::restoreNvmData(uint8_t* nvmData, uint16_t length)
{

  /* NVM expected pattern */
  /* 0xAB X 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 */
  /* ROOM_ID NAME_FIRST_BYTE ...22 ... NAME_LAST_BYTE   0 */
  /* ROOM_ID ....... 
  X times repeated */
  if(nvmData != nullptr){
    /* validate data correctness */
    if(nvmData[0] == 0xAB){ /* Magic number written during successfull nvmWrite() */
      nvmMetadata.restoredSuccessfully = 1;
    }

    if(nvmMetadata.restoredSuccessfully){
      nvmMetadata.numberOfTranslations = nvmData[1];

      /* 25 bytes offset is needed to have right padding */
      uint16_t offset = 25;
      if(nvmMetadata.numberOfTranslations <= MAX_NUMBER_OF_ROOM_NAME_TRANSLATIONS){
        for(uint8_t translationIndex = 0; translationIndex < nvmMetadata.numberOfTranslations; translationIndex++){
          /* safe mech */
          if((offset + 25) > length){
            break;
          }

          uint8_t roomId = nvmData[offset]; /* First byte */
          uint8_t strArr[24] = {'\0'};
          memcpy(strArr, &nvmData[offset+1], 23); /* max length to ensure '\0' at the end */
          /* Construct room name string */
          String roomName = String((char*)strArr);

          
          roomNamesMapping.insert({roomId,roomName});
          

          offset += 25;
        }
      }else { 
        nvmMetadata.numberOfTranslations  = 0; 
      }

    }else{
      Logger::log("HttpServer://Failure during NVM data restore try");
    }
  }
}

bool HomeLightHttpServer::processLinkAsyncRequest(WiFiClient& client)
{
  /* Retrieve request from pattern : 'GET /request HTTP/1.1' */
  String linkRequest = header.substring(
    String("GET /").length(), 
    (header.length() - (String(" HTTP/1.1").length()+2) )
  );

  if(processParameterizedAsyncRequests(linkRequest, client)){
    return true;
  }

  return false;
}

void HomeLightHttpServer::processLinkRequestData(WiFiClient& client)
{
  /* Retrieve request from pattern : 'GET /request HTTP/1.1' */
  String linkRequest = header.substring(
    String("GET /").length(), 
    (header.length() - (String(" HTTP/1.1").length()+2) )
  );

  Logger::log("Request : " + linkRequest);

  /* If request is not known in list of constant commands */
  if(!processConstantRequests(linkRequest, client))
  {
    /* Process request in terms of parameterized command (e.g. brightness&VALUE )*/
    if(!processParameterizedRequests(linkRequest, client))
    {
      Logger::log("Invalid request received : " + linkRequest);
    }
  }
}

bool HomeLightHttpServer::loadConfigFromFile(JsonDocument& doc){
  roomNamesMapping.clear();

  for(uint8_t i = 0 ; i < 15; i++){
    String roomId = String(doc["RoomsSetup"][i]["id"]);
    String roomName = String(doc["RoomsSetup"][i]["name"]);

    if(roomId != "null" && roomName != "null"){
      if(roomId.toInt() < 255 && roomName.length() < 25){
        roomNamesMapping.insert({roomId.toInt(), roomName});
      }
    }else 
    {
      break;
    }
  }

  DataContainer::setSignalValue(SIG_ROOM_NAMES_MAPPING, RoomNamesMapping(roomNamesMapping));

  /* no error */
  return false;
}


String HomeLightHttpServer::getRoomsCfgJson()
{
  if(roomNamesMapping.size() > 0){
    String roomConfigJson = "\"RoomsSetup\":[";


    for(auto& room : roomNamesMapping){
      roomConfigJson += "{\"id\":\""+String(room.first)+"\", \"name\":\""+room.second+"\"},";
    }

    roomConfigJson += "]]";
    roomConfigJson.replace(",]", "");

    return roomConfigJson;
  }

  return "";
}

bool HomeLightHttpServer::processConstantRequests(const String& request, WiFiClient& client)
{
  bool retVal = false;
  /* Iterate through known requests (commands) array */
  for(uint8_t knownRequest = 0; knownRequest < constantRequests.size(); knownRequest ++)
  {
    /* Does received request match to current known request from table? */
    if(request == constantRequests[knownRequest]) {
      /* Check if there is known handler function for matched request */
      if(knownRequest < constantRequestHandlers.size())
      {
        /* Check if access level allows to enter the request */
        if(secAccessLevel >= constantRequestHandlers.at(knownRequest).second){
          /* Run function assigned to received command */
          constantRequestHandlers.at(knownRequest).first(client);
          retVal = true;
        }else 
        {
          /* Redirect client to main page as security access is too low */
          client.println("<meta http-equiv='refresh' content='0; url=http://"+ ipAddressString +"'>");
        }
        break;
      }
    }
  }

  /* Return FALSE in case of unknown request received, otherwise TRUE */
  return retVal;
}

bool HomeLightHttpServer::processParameterizedRequests(String& request, WiFiClient& client)
{
  MatchState matcher;
  bool retVal = false;

  /* Set received request as target for search engine */
  matcher.Target(const_cast<char*>(request.c_str()));

  /* Iterate through known requests (commands) array */
  for(uint8_t knownRequest = 0; knownRequest < parameterizedRequests.size(); knownRequest ++)
  {
    /* Try to find currently inspected knownRequest in the request string */
    char matchReqult = matcher.Match(parameterizedRequests[knownRequest].c_str());

    /* Substring with known command found in received 'request' */
    if(matchReqult > 0)
    {
      /* Handler for received request is not missing */
      if(knownRequest < parameterizedRequestHandlers.size())
      {
        /* Check if access level allows to enter the request */
        if(secAccessLevel >= parameterizedRequestHandlers.at(knownRequest).second){
          parameterizedRequestHandlers.at(knownRequest).first(request, client);
          retVal = true;

          Logger::log("Request handler found at : " + String((int)knownRequest));
        }else 
        {
          /* Redirect client to main page as security access is too low */
          client.println("<meta http-equiv='refresh' content='0; url=http://"+ ipAddressString +"'>");
        }
        break;
      }
    }
  }

  return retVal;
}

bool HomeLightHttpServer::processParameterizedAsyncRequests(String& request, WiFiClient& client)
{
  MatchState matcher;
  bool retVal = false;

  /* Set received request as target for search engine */
  matcher.Target(const_cast<char*>(request.c_str()));

  /* Iterate through known requests (commands) array */
  for(uint8_t knownRequest = 0; knownRequest < parameterizedAsyncRequests.size(); knownRequest ++)
  {
    /* Try to find currently inspected knownRequest in the request string */
    char matchReqult = matcher.Match(parameterizedAsyncRequests[knownRequest].c_str());

    /* Substring with known command found in received 'request' */
    if(matchReqult > 0)
    {
      /* Handler for received request is not missing */
      if(knownRequest < parameterizedAsyncRequestHandlers.size())
      {
        /* Check if access level allows to enter the request */
        if(secAccessLevel >= parameterizedAsyncRequestHandlers.at(knownRequest).second){
          //Logger::log("Running async function handler at index : " + String((int)knownRequest) + " for request " + request);
          parameterizedAsyncRequestHandlers.at(knownRequest).first(request, client);
          retVal = true;
        }
        break;
      }
    }
  }

  return retVal;
}

bool HomeLightHttpServer::processCredentialsApiRequest(WiFiClient& client)
{
  const String linkRequest = header.substring(
      String("GET /").length(),
      header.length() - (String(" HTTP/1.1").length() + 2));

  const bool isApply = linkRequest.startsWith("credentialsApply&");
  if (!isApply && linkRequest != "credentialsStatus" && linkRequest != "credentialsCommit" && linkRequest != "credentialsAbort")
    return false;

  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: application/json; charset=UTF-8");
  client.println("Cache-Control: no-store");
  client.println();

  if (secAccessLevel < e_ACCESS_LEVEL_SERVICE_MODE)
  {
    client.println("{\"ok\":false,\"error\":\"Service access required.\"}");
    return true;
  }

  if (linkRequest == "credentialsStatus")
  {
    const auto callback = DataContainer::getSignalValue(CBK_GET_CREDENTIALS_ROLLOUT_STATUS_JSON);
    const auto *getStatus = std::any_cast<std::function<String()>>(&callback);
    client.println(getStatus && *getStatus ? (*getStatus)() : String("{\"state\":\"idle\",\"nodes\":[]}"));
  }
  else if (linkRequest == "credentialsAbort")
  {
    CredentialsRollout::abort();
    if (CredentialsRollout::getState() != CredentialsRollout::State::Running)
      CredentialsRollout::reset();
    client.println("{\"ok\":true}");
  }
  else if (linkRequest == "credentialsCommit")
  {
    const bool applied = CredentialsRollout::commitLocal();
    client.println(applied ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Nothing to apply.\"}");
    client.flush();
    if (applied)
      std::any_cast<ResetDeviceCallback>(DataContainer::getSignalValue(CBK_RESET_DEVICE))(
          2000, RestartReason::CredentialsUpdate);
  }
  else
  {
    JsonDocument doc;
    const String body = linkRequest.substring(String("credentialsApply&").length());
    if (deserializeJson(doc, body.c_str()) != DeserializationError::Code::Ok)
    {
      client.println("{\"ok\":false,\"error\":\"Invalid request.\"}");
      return true;
    }
    const String ssid = String(doc["network"] | "");
    const String wifiPassword = String(doc["netPwd"] | "");
    const String panelPassword = String(doc["cfgPwd"] | "");
    String error;

    if (!CredentialsRollout::validate(ssid, wifiPassword, panelPassword, error))
    {
      client.println("{\"ok\":false,\"error\":\"" + error + "\"}");
    }
    else if (CredentialsRollout::knownSlaveCount() == 0)
    {
      /* Nobody else to update - change this node right away */
      if (CredentialsRollout::applyLocalDirectly(ssid, wifiPassword, panelPassword, error))
      {
        client.println("{\"ok\":true,\"mode\":\"local\"}");
        client.flush();
        std::any_cast<ResetDeviceCallback>(DataContainer::getSignalValue(CBK_RESET_DEVICE))(
            2000, RestartReason::CredentialsUpdate);
      }
      else
      {
        client.println("{\"ok\":false,\"error\":\"" + error + "\"}");
      }
    }
    else if (CredentialsRollout::start(ssid, wifiPassword, panelPassword, error))
    {
      client.println("{\"ok\":true,\"mode\":\"rollout\"}");
    }
    else
    {
      client.println("{\"ok\":false,\"error\":\"" + error + "\"}");
    }
  }
  return true;
}

struct RfButtonsStatus
{
  size_t count;
  bool learning;
  bool available;
};

static RfButtonsStatus readRfButtonsStatus(const RFButtonsControlAPI *api)
{
  return {
    api && api->getConnectedButtonCount ? api->getConnectedButtonCount() : 0,
    api && api->isLearningActive && api->isLearningActive(),
    api && api->startLearningMode && api->resetConnectedButtons};
}

bool HomeLightHttpServer::processLastEventApiRequest(WiFiClient& client)
{
  const bool isPost = header.startsWith("POST /");
  if (!isPost && !header.startsWith("GET /"))
    return false;
  const unsigned pathStart = isPost ? 6 : 5;
  const int pathEnd = header.indexOf(' ', pathStart);
  if (pathEnd < 0)
    return false;
  const String path = header.substring(pathStart, pathEnd);
  const bool startLearning = isPost && path == "lastDigitalEvent?rf=start";
  const bool clearButtons = isPost && path == "lastDigitalEvent?rf=clear";
  const bool resetRemoteLayout = isPost && path == "lastDigitalEvent?remoteLayout=reset";
  if ((!isPost && path != "lastDigitalEvent") || (isPost && !startLearning && !clearButtons && !resetRemoteLayout))
    return false;

  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: application/json; charset=UTF-8");
  client.println("Cache-Control: no-store");
  client.println("Connection: close");
  client.println();

  if (secAccessLevel < e_ACCESS_LEVEL_SERVICE_MODE)
  {
    client.println("{\"ok\":false,\"error\":\"Service access required.\"}");
    return true;
  }

  DigitalEventOccurrence last;
  std::any lastAny = DataContainer::getSignalValue(SIG_LAST_DIGITAL_EVENT);
  if (const auto *value = std::any_cast<DigitalEventOccurrence>(&lastAny))
    last = *value;
  else
    last = DigitalEventOccurrence{0, "", ""};

  const auto rfValue = DataContainer::getSignalValue(SIG_RF_BUTTONS_CTRL_API);
  const auto *rf = std::any_cast<RFButtonsControlAPI>(&rfValue);
  auto rfStatus = readRfButtonsStatus(rf);
  const auto roleValue = DataContainer::getSignalValue(SIG_IS_RC_SERVER);
  const auto *master = std::any_cast<bool>(&roleValue);
  const bool isMaster = master && *master;
  const char *error = nullptr;
  if (startLearning || clearButtons)
  {
    if (!rfStatus.available)
    {
      error = "RF receiver unavailable.";
    }
    else
    {
      if (startLearning)
        rf->startLearningMode();
      else
        rf->resetConnectedButtons();

      rfStatus = readRfButtonsStatus(rf);
      if (startLearning && !rfStatus.learning)
        error = "Could not start RF learning. The RF button list may be full.";
      else if (clearButtons && rfStatus.count != 0)
        error = "Could not save the cleared RF button list.";
    }
  }
  if (resetRemoteLayout)
  {
    if (!isMaster)
    {
      error = "Remote node layout reset is available only on the master node.";
    }
    else
    {
      const auto callback = DataContainer::getSignalValue(CBK_RESET_REMOTE_NODE_LAYOUT);
      const auto *resetLayout = std::any_cast<std::function<bool()>>(&callback);
      if (!resetLayout || !*resetLayout || !(*resetLayout)())
        error = "Could not save the cleared remote node layout.";
    }
  }

  JsonDocument response;
  response["LastEventId"] = String(static_cast<unsigned long long>(last.eventId));
  response["LastEventSource"] = last.source;
  response["EventTime"] = last.time;
  response["RfButtonCount"] = rfStatus.count;
  response["RfLearningActive"] = rfStatus.learning;
  response["RfAvailable"] = rfStatus.available;
  if (isMaster)
  {
    const auto callback = DataContainer::getSignalValue(CBK_GET_KNOWN_REMOTE_NODE_COUNT);
    const auto *getCount = std::any_cast<std::function<size_t()>>(&callback);
    if (getCount && *getCount)
      response["KnownRemoteNodeCount"] = (*getCount)();
  }
  if (isPost)
  {
    response["ok"] = error == nullptr;
    if (error)
      response["error"] = error;
  }
  String json;
  serializeJson(response, json);
  client.println(json);
  return true;
}

bool HomeLightHttpServer::processSoftwareUpdateApiRequest(WiFiClient& client)
{
  const String linkRequest = header.substring(
      String("GET /").length(),
      header.length() - (String(" HTTP/1.1").length() + 2));

  const bool isInstallRequest = linkRequest.startsWith("softwareUpdateInstall&");
  const bool isApiRequest =
      linkRequest == "softwareUpdateVersions" ||
      linkRequest == "softwareUpdateStatus" ||
      linkRequest == "softwareUpdateRestart" ||
      isInstallRequest;
  if (!isApiRequest)
    return false;

  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: application/json; charset=UTF-8");
  client.println("Cache-Control: no-store");
  client.println();

  if (secAccessLevel < e_ACCESS_LEVEL_SERVICE_MODE)
  {
    client.println("{\"ok\":false,\"error\":\"Service access required.\"}");
    return true;
  }

  if (linkRequest == "softwareUpdateVersions")
    constantHandler_softwareUpdateVersions(client);
  else if (linkRequest == "softwareUpdateStatus")
    constantHandler_softwareUpdateStatus(client);
  else if (linkRequest == "softwareUpdateRestart")
    constantHandler_softwareUpdateRestart(client);
  else
  {
    String request = linkRequest;
    parameterizedHandler_softwareUpdateInstall(request, client);
  }
  return true;
}


/* Reads remaining headers and the body of a POST request, then rewrites the request line to
   'GET /<path><body> HTTP/1.1' so the existing handlers receive the same string as before */
static void convertPostToGetRequest(String& requestLine, WiFiClient& client)
{
  if (!requestLine.startsWith("POST /"))
    return;

  const unsigned long start = millis();
  const unsigned long timeoutMs = 2000;
  const size_t maxBodySize = 2048;
  size_t contentLength = 0;
  String line = "";

  /* Read headers until the blank line, looking for Content-Length */
  while (client.connected() && millis() - start < timeoutMs)
  {
    if (!client.available())
      continue;
    char c = client.read();
    if (c != '\n')
    {
      line += c;
      continue;
    }
    line.trim();
    if (line.length() == 0)
      break;
    line.toLowerCase();
    if (line.startsWith("content-length:"))
      contentLength = line.substring(String("content-length:").length()).toInt();
    line = "";
  }

  /* Body-less POST (payload still in the URL) keeps the original "POST /..." line, which handlers like
     getExtendedControls/saveRtcEvents rely on (leading '/' preserved by the 5-char substring) */
  if (contentLength == 0)
    return;

  if (contentLength > maxBodySize)
    contentLength = maxBodySize;

  String body = "";
  while (body.length() < contentLength && client.connected() && millis() - start < timeoutMs)
  {
    if (client.available())
      body += (char)client.read();
  }

  /* Strip "POST /" prefix and " HTTP/1.1\r\n" suffix */
  String path = requestLine.substring(String("POST /").length(), requestLine.length() - (String(" HTTP/1.1").length() + 2));
  requestLine = "GET /" + path + body + " HTTP/1.1\r\n";
}

extern const uint8_t logo_hcs_png_start[] asm("_binary_res_logo_hcs_png_start");
extern const uint8_t logo_hcs_png_end[] asm("_binary_res_logo_hcs_png_end");
extern const uint8_t fav_logo_png_start[] asm("_binary_res_favLogo_png_start");
extern const uint8_t fav_logo_png_end[] asm("_binary_res_favLogo_png_end");

void HomeLightHttpServer::handleClientRequest()
{
  client = server.available(); 
  if (client) {                             // If a new client connects,
    /* Synchronous request can only be accepted when there is no async */
    if(HTTPAsyncRequestHandler::getProcessingState() == ASYNC_NO_REQUEST){
      currentTime = millis();
      previousTime = currentTime;
      String currentLine = "";                // make a String to hold incoming data from the client
      while (client.connected() && currentTime - previousTime <= timeoutTime) {  // loop while the client's connected
        currentTime = millis();
        if (client.available()) {             
          char requestLine = client.read();          
          //Serial.write("request " + requestLine);                   
          header += requestLine;
          if (requestLine == '\n') {                    // if the byte is a newline character
            // if the current line is blank, you got two newline characters in a row.
            // that's the end of the client HTTP request, so send a response:
            if (currentLine.length() == 0) {
              convertPostToGetRequest(header, client);
              const bool favRequested = header.startsWith("GET /favLogo.png") || header.startsWith("GET /favicon.ico");
              if (favRequested || header.startsWith("GET /logo_hcs.png"))
              {
                const uint8_t *logoStart = favRequested ? fav_logo_png_start : logo_hcs_png_start;
                const size_t logoSize = favRequested ? (fav_logo_png_end - fav_logo_png_start) : (logo_hcs_png_end - logo_hcs_png_start);
                client.println("HTTP/1.1 200 OK");
                client.println("Content-Type: image/png");
                client.println("Cache-Control: public, max-age=86400");
                client.print("Content-Length: ");
                client.println(logoSize);
                client.println("Connection: close");
                client.println();
                client.write(logoStart, logoSize);
                header = "";
                client.stop();
                return;
              }

              if (processCredentialsApiRequest(client))
              {
                header = "";
                client.stop();
                return;
              }

              if(processLinkAsyncRequest(client)){
                /* Received async request, further processing of this function must be dropped */
                header = "";
                client.setTimeout(10);
                return;
              }

              if (processLastEventApiRequest(client))
              {
                header = "";
                client.stop();
                return;
              }

              if (processSoftwareUpdateApiRequest(client))
              {
                header = "";
                client.stop();
                return;
              }

                // // HTTP headers always start with a response code (e.g. HTTP/1.1 200 OK)
              // // and a content-type so the client knows what's coming, then a blank line:
              client.println("HTTP/1.1 200 OK");
              client.println("Content-Type: text/html; charset=UTF-8\r\n");
              // client.println("Connection: close");
              client.println();
              client.println("<!DOCTYPE html>");
              client.println("<head>");
              client.println(pageHead);
              client.println(style_css);
              client.println(tempGaugeCSS);
              client.println(renderRoomsJS);
              client.println(javascript);
              client.println(tempGaugeJS);
              client.println("</head>");

              // Web Page Heading
              client.println("<body><div class=\"wrapper\">");
              client.println(popupContent);

              /* Process request only when user interface is NOT blocked */
              Logger::log("Processing link...");
              processLinkRequestData(client);

              // TEMPORARY DISABLED DUE TO PERFORMANCE ISSUES
              // client.println("<script>\
              //   setInterval(getNotifications, 9325);\
              // </script>");

              client.println("<footer><img src=\"/logo_hcs.png\" alt=\"Home Control Station\" style=\"display:block;margin:0 auto 8px;width:140px;height:auto;opacity:.85\"><p>&copy; 2026 " DEVELOPER " · version " BUILD_VERSION "</p></footer>");

              client.println("</div>");
              client.println("</body></html>");            
              client.println();
              break;


            } else { // if you got a newline, then clear currentLine
              currentLine = "";
            }
          }
        }
      }
      // Clear the header variable
      header = "";

      // Close the connection
      client.stop();
    }
  }
}

void HomeLightHttpServer::onDeviceDescriptionChange(std::any newDescriptionVector) 
{
  //Wlasny Http Servra wektor urzadzen On Off 
  descriptionVector = (std::any_cast<std::vector<DeviceDescription>>(newDescriptionVector));

  deviceToRoomMappingList.clear();

  for(auto& device : descriptionVector){
    if(deviceToRoomMappingList.find(device.roomId) == deviceToRoomMappingList.end())
    {
      /* First device in this room */
      std::vector<DeviceDescription*> roomDevicesVector = {&device};
      deviceToRoomMappingList.insert({device.roomId, roomDevicesVector});
    }else 
    {
      /* Add to already existing record, as there already are other devices in this room */
      deviceToRoomMappingList.find(device.roomId)->second.push_back(&device);

    }
  }

}

void HomeLightHttpServer::generateAsyncPageContentJson(WiFiClient& client)
{
  client.println("{");
  // Logger::log("{");
  uint8_t roomIteratorCount = 1;
  for(auto& room : deviceToRoomMappingList)
  {
    uint8_t deviceIteratorCount = 1;

    if(roomNamesMapping.find(room.first) == roomNamesMapping.end()){
      client.println("\""+String((int)room.first)+"\": [");
      // Logger::log("\""+String((int)room.first)+"\": [");
    }else
    {
      client.println("\""+roomNamesMapping.find(room.first)->second+"\": [");
      // Logger::log("\""+roomNamesMapping.find(room.first)->second+"\": [");
    }
    for(auto& deviceInThisRoom : room.second){
      client.println("{");
      // Logger::log("{");
      client.println("\"id\":" + String((int)deviceInThisRoom->deviceId) + ",");
      // Logger::log("\"id\":" + String((int)deviceInThisRoom->deviceId) + ",");
      client.println("\"name\":\"" + deviceInThisRoom->deviceName + "\",");
      // Logger::log("\"name\":\"" + deviceInThisRoom->deviceName + "\",");
      if(deviceInThisRoom->isEnabled){
        client.println("\"status\":\"on\",");
        // Logger::log("\"status\":\"on\",");
      }else {
        client.println("\"status\":\"off\",");
        // Logger::log("\"status\":\"off\",");
      }
      client.println("\"hasBrightness\":" + String((int)deviceInThisRoom->customBytes[0]) + ",");
      client.println("\"brightness\":" + String((int)deviceInThisRoom->customBytes[1]));
      // Logger::log("\"brightness\":" + String((int)deviceInThisRoom->customBytes[1]));
      if(deviceIteratorCount < room.second.size()){
        client.println("},");
        // Logger::log("},");
      }else {
        client.println("}");
        // Logger::log("}");
      }
      deviceIteratorCount++;
    }
    
    if(roomIteratorCount < deviceToRoomMappingList.size()){
      client.println("],");
      // Logger::log("],");
    }else 
    {
      client.println("]");
      // Logger::log("]");
    }
    roomIteratorCount++;
  }
  client.println("}");
  // Logger::log("}");
}

void HomeLightHttpServer::generateConfigSlotUi(uint8_t slotNumber, DeviceConfigSlotType& slot, WiFiClient& client)
{
  client.println("<div class=\"device-container\" id=\"device-" + String((int)slotNumber) + "\">");

  if(slot.isActive)
  {
    client.println("<label class=\"slot-header\">");
    client.println("<input id=\"enabled" + String((int)slotNumber) + "\" type=\"checkbox\" checked> Memory slot " + String((int)slotNumber) + "<span class=\"status-text\">Enabled</span>");
    client.println(labelEnd);
  }
  else
  {
    client.println("<label class=\"slot-header\">");
    client.println("<input id=\"enabled" + String((int)slotNumber) + "\" type=\"checkbox\"> Memory slot " + String((int)slotNumber) + "<span class=\"status-text\">Enabled</span>");
    client.println(labelEnd);
  }

  client.println("<input type=\"text\" style=\"visibility:hidden;display:none;\" id=\"identifier" + String(slotNumber) + "\" value=\"" + String((int)slotNumber) + "\">");

  client.println(labelStart);
  client.println("Name:<input type=\"text\" maxlength=\"24\" id=\"name" + String(slotNumber) + "\" value=\"" + String(slot.deviceName) + "\">");
  client.println(labelEnd);

  GeneratedDeviceConfigWidgets::emitTypeSelector(slotNumber, slot.deviceType, client);

  client.println(labelStart);
  client.println("Pin:<select type=\"text\" id=\"pin" + String(slotNumber) + "\" value=\"" + String((int)slot.pinNumber) + "\">");
  for(uint8_t pin = 1; pin < 49; ++pin)
  {
    if (!GeneratedDeviceRegistry::isConfigurableGpio(pin)) continue;
    const String selected = slot.pinNumber == pin ? " selected" : "";
    client.println("<option value=\"" + String((int)pin) + "\"" + selected + ">" + String((int)pin) + "</option>");
  }
  client.println("</select>");
  client.println(labelEnd);

  client.println(labelStart);
  client.println("Room ID:<input type=\"text\" id=\"room" + String(slotNumber) + "\" value=\"" + String((int)slot.roomId) + "\">");
  client.println(labelEnd);

  GeneratedDeviceConfigWidgets::emitGeneratedCustomFields(slotNumber, slot.deviceType, slot, client);
  client.println("</div>");
}

/* ========= CONFIG ==============*/

static const char* restartReasonLabel(RestartReason reason)
{
  switch (reason)
  {
    case RestartReason::OnDemand: return "Reset on demand";
    case RestartReason::GpioConfigUpdate: return "GPIO configuration update";
    case RestartReason::NodeConfigUpdate: return "Node configuration update";
    case RestartReason::ConfigImport: return "Configuration import";
    case RestartReason::CredentialsUpdate: return "Credentials update";
    case RestartReason::WifiCredentialsRollback: return "Wi-Fi credentials rollback";
    case RestartReason::ExtendedMemorySetup: return "Extended memory setup";
    case RestartReason::FirmwareUpdate: return "Firmware update";
    case RestartReason::FactoryReset: return "Factory reset";
    case RestartReason::ScheduledMaintenance: return "Scheduled maintenance";
    case RestartReason::RemoteNodeLayoutReset: return "Remote nodes layout reset";
    case RestartReason::Unknown: return "Unknown reason";
  }
  return "Unknown reason";
}

void HomeLightHttpServer::printConfigPage(WiFiClient& client)
{
  NodeConfiguration currentConfig = 
    std::any_cast<NodeConfiguration>(DataContainer::getSignalValue(SIG_DEVICE_CONFIGURATION));

  client.println("<script>function goToDevicesManagement() {\
        var url = `/localDevices`;\
        window.location.href = url;\
    }\
    function goToRoomSettings() {\
        var url = `/roomAssignment`;\
        window.location.href = url;\
    }\
    function goToNetIns() {\
        var url = `/networkInspection`;\
        window.location.href = url;\
    }\
    function goToDisplayDevices(){\
      var url = `/displayDevices`;\
      window.location.href = url;\
    }\
    function sysPropert() {\
        var url = `/sysDetails`;\
        window.location.href = url;\
    }\
    function massErase(){\
        var url = `/masseraseviahttp`;\
        window.location.href = url;\
    }\
    function digitalBtn(){\
        var url = `/digBtn`;\
        window.location.href = url;\
    }\
    function unmappedEvents(){\
      var url = `/unmappedEvents`;\
      window.location.href = url;\
    }\
    function enablingConditions(){\
      var url = `/enablingConditions`;\
      window.location.href = url;\
    }\
    function rtcEvents(){\
      var url = `/rtcEvents`;\
      window.location.href = url;\
    }\
    function softwareUpdate(){\
      window.location.href = `/softwareUpdate`;\
    }\
    function resetDevice(){\
        var url = `/resetDevice`;\
        window.location.href = url;\
    }</script>");


  const String yesNotSelected = "<option value=\"yes\">Yes</option>";
  const String noNotSelected = "<option value=\"no\">No</option>";
  const String yesSelected = "<option selected=\"selected\" value=\"yes\">Yes</option>";
  const String noSelected = "<option selected=\"selected\" value=\"no\">No</option>";

  std::any localAny = DataContainer::getSignalValue(CBK_GET_CURRENT_TIME);
  if (auto p = std::any_cast<std::function<RtcTime()>>(&localAny)) {
      auto getTimeCallback = *p;
      String currentTime = getTimeCallback().toString(); // Get the current time as a string

    client.printf("<div class=\"current-time\">System time: <span id=\"currentDateTime\">%s</span></div>\n", currentTime.c_str());

    // skrypt inicjalizujący
    client.println("<script>");
    client.println("document.addEventListener('DOMContentLoaded', function() {");
    // Przekazanie początkowego czasu z serwera jako argument
    client.println("  const initialTime = '" + currentTime + "';");
    // Wywołanie funkcji aktualizującej zegar
    client.println("  updateLocalDateTime(initialTime, 'currentDateTime');");
    client.println("});");
    client.println("</script>");
  } 
  else {
    Serial.printf("Błąd typu. Oczekiwano: std::function<RtcTime()>\n");
    client.println("<div class=\"error\">Błąd odczytu czasu</div>");
  }

  

  client.println("\
    <div class=\"container settings-wide\">\
    <form onsubmit=\"return false;\">");
  client.println("<div class=\"settings-card\">");
  client.println("<div class=\"header\">General configuration</div>");
  
  /* exclusion for ServiceMode Access level only */
  if(secAccessLevel < e_ACCESS_LEVEL_SERVICE_MODE){
    client.println("<div class=\"access-level-hidder\" >");
  }
  /* intended TAB */
    /* Is Http Server configuration */

    /* Temporary disabled as there is no planned feature to disable HTTP server */
    // client.println("<label>HTTP Server:<select name=\"isHTTPServer\">");
    // if(currentConfig.isHttpServer)
    // {
    //   client.println(yesSelected);
    //   client.println(noNotSelected);
    // }else
    // {
    //   client.println(yesNotSelected);
    //   client.println(noSelected);
    // }
    // client.println("</select></label>");

    /* Is RC Server configuration */
    client.println("<label>Is Master:<select name=\"isRCServer\">");
    if(currentConfig.isRcServer)
    {
      client.println(yesSelected);
      client.println(noNotSelected);
    }else
    {
      client.println(yesNotSelected);
      client.println(noSelected);
    }
    client.println("</select></label>");  

    /* Device type  */
      client.println("<label>Type:<input type=\"text\" value=\"" +
                     String(hardwareNodeTypeName(currentConfig.nodeType)) +
                     "\" readonly></label>");

      /* MAC address - bytes are stored little-endian (first MAC octet in the lowest byte) */
      String macString = "N/A";
      std::any macAny = DataContainer::getSignalValue(SIG_MAC_ADDRESS);
      if (auto macPtr = std::any_cast<uint64_t>(&macAny))
      {
        char macBuffer[18];
        snprintf(macBuffer, sizeof(macBuffer), "%02X:%02X:%02X:%02X:%02X:%02X",
                 (unsigned)(*macPtr & 0xFF), (unsigned)((*macPtr >> 8) & 0xFF),
                 (unsigned)((*macPtr >> 16) & 0xFF), (unsigned)((*macPtr >> 24) & 0xFF),
                 (unsigned)((*macPtr >> 32) & 0xFF), (unsigned)((*macPtr >> 40) & 0xFF));
        macString = macBuffer;
      }
      client.println("<label>MAC address:<input type=\"text\" value=\"" + macString + "\" readonly></label>");

  if(secAccessLevel < e_ACCESS_LEVEL_SERVICE_MODE){
    client.println("</div>");
  }

  const bool credentialsManagedSeparately = currentConfig.configurationInitialized;
  if(!credentialsManagedSeparately){
    /* Network SSID */
    client.println("<label>SSID:<input value=\"");
    client.println(currentConfig.networkSSID);
    client.println("\" type=\"text\" name=\"SSID\"></label>");

    /* Network Password */
    client.println("<label>WiFi Password:<input value=\"");
    client.println(currentConfig.networkPassword);
    client.println("\" type=\"text\" name=\"Password\"></label>");

    /* Panel Password */
    client.println("<label>Panel Password:<input value=\"");
    client.println(currentConfig.panelPassword);
    client.println("\" type=\"text\" name=\"UserPassword\"></label>");
  }else{
    /* Already configured: Apply keeps the stored credentials, they are changed by a dedicated feature below */
    client.println("<input type=\"hidden\" name=\"SSID\" value=\"" + currentConfig.networkSSID + "\">");
    client.println("<input type=\"hidden\" name=\"Password\" value=\"" + currentConfig.networkPassword + "\">");
    client.println("<input type=\"hidden\" name=\"UserPassword\" value=\"" + currentConfig.panelPassword + "\">");
  }

    /* Apply button*/
  client.println("<div class=\"error-button\" onclick=\"showMessage('Sure you wanna change Node settings? Device will be restarted afterwards.', applySettings)\">Apply</div>");  
  client.println("</div>");
  if(credentialsManagedSeparately){
    client.println("<hr class=\"custom-hr\">");
    client.println("<div class=\"settings-card\">");
    client.println("<div class=\"header\">Network credentials</div>");
    client.println("<label>SSID:<input value=\"" + currentConfig.networkSSID + "\" type=\"text\" id=\"newSSID\"></label>");
    client.println("<label>WiFi Password:<input value=\"" + currentConfig.networkPassword + "\" type=\"text\" id=\"newWifiPassword\"></label>");
    client.println("<label>Panel Password:<input value=\"" + currentConfig.panelPassword + "\" type=\"text\" id=\"newPanelPassword\"></label>");
    client.println("<div class=\"error-button\" onclick=\"showMessage('Change WiFi credentials and panel password? " +
      String(currentConfig.isRcServer ? "Other nodes will be updated first. " : "") +
      "Device will be restarted afterwards.', changeCredentials)\">Change credentials</div>");
    client.println("</div>");
  }
  client.println("<hr class=\"custom-hr\"><br>");
  client.println("<div class=\"settings-card\">");
  client.println("<div class=\"header\">Day time configuration</div>");
  {
    auto timeValue = [](uint8_t hh, uint8_t mm) -> String {
      if (hh > 23 || mm > 59) return String("");
      char buf[6];
      snprintf(buf, sizeof(buf), "%02u:%02u", hh, mm);
      return String(buf);
    };
    const DayTimeRanges &dt = currentConfig.dayTimeRanges;
    client.println("<label>Morning start:<input type=\"time\" id=\"dtMorningStart\" value=\"" + timeValue(dt.morningStart_hh, dt.morningStart_mm) + "\"></label>");
    client.println("<label>Morning end:<input type=\"time\" id=\"dtMorningEnd\" value=\"" + timeValue(dt.morningEnd_hh, dt.morningEnd_mm) + "\"></label>");
    client.println("<label>Evening start:<input type=\"time\" id=\"dtEveningStart\" value=\"" + timeValue(dt.eveningStart_hh, dt.eveningStart_mm) + "\"></label>");
    client.println("<label>Evening end:<input type=\"time\" id=\"dtEveningEnd\" value=\"" + timeValue(dt.eveningEnd_hh, dt.eveningEnd_mm) + "\"></label>");
    client.println("<label>Time zone (UTC offset, hours):<input type=\"number\" id=\"dtTimeZone\" min=\"-12\" max=\"14\" step=\"1\" value=\"" + String((int)currentConfig.timeZoneOffset) + "\"></label>");
  }
  client.println("<div class=\"settings-note\">Leave all four time fields empty to disable day time conditions. Morning start &lt; Morning end &le; Evening start &lt; Evening end.</div>");
  client.println("<div class=\"button-link\" onclick=\"saveDayTime()\">Save day time</div>");
  client.println(R"DTSCRIPT(<script>
  function saveDayTime() {
    const ids = ['dtMorningStart', 'dtMorningEnd', 'dtEveningStart', 'dtEveningEnd'];
    const values = ids.map(id => document.getElementById(id).value);
    const filled = values.filter(Boolean).length;
    const zone = Number(document.getElementById('dtTimeZone').value);
    if (filled !== 0 && filled !== 4) { alert('Fill all four time fields or leave all of them empty.'); return; }
    if (!Number.isInteger(zone) || zone < -12 || zone > 14) { alert('Time zone must be an integer between -12 and 14.'); return; }
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/saveDayTime&ms=' + values[0] + '&me=' + values[1] + '&es=' + values[2] + '&ee=' + values[3] + '&tz=' + zone, true);
    xhr.onreadystatechange = () => { if (xhr.readyState === 4) window.location.href = '/config'; };
    xhr.send();
  }
  </script>)DTSCRIPT");
  client.println("</div>");
  client.println("<hr class=\"custom-hr\"><br>");
  client.println("<div class=\"settings-card\">");
  client.println("<div class=\"header\">System info</div>");

  /* Extended memory usage */
  ExtendedMemoryCtrlAPI extMemoryFunctions = 
        std::any_cast<ExtendedMemoryCtrlAPI>(DataContainer::getSignalValue(SIG_EXT_MEM_CTRL_API));
  // client.println("<label>Memory usage:<input disabled value=\"");
  // client.println(String((int)extMemoryFunctions.getCurrentMemoryUsage()) + " / 2 500 bytes");
  // client.println("\" type=\"text\" \"></label>");

  int memoryUsagePercent = (int)((float)extMemoryFunctions.getCurrentMemoryUsage() / MAX_EXT_MEMORY_SIZE_TOTAL * 100.f);

  client.println("<label>Memory usage: <div class=\"memory-bar\" id=\"memoryBar\">");
  client.println("<div class=\"memory-bar-fill\" id=\"memoryBarFill\"></div>");
  client.println("</div></label>");
  client.println("<script>\
    function setMemoryBarValue(value) {\
      const bar = document.getElementById('memoryBarFill');\
      const clampedValue = Math.min(100, Math.max(0, value));\
      bar.style.width = clampedValue + '%';\
    }\
    setMemoryBarValue("+String((int)memoryUsagePercent)+");\
  </script>");

  

  /* Time when system was launched */

  RtcTime time = std::any_cast<RtcTime>(DataContainer::getSignalValue(SIG_STARTUP_TIME));
  client.println("<label>Launch time:<input value=\"");
  client.println(time.toString());
  client.println("\" type=\"text\" disabled></label>");

  const auto resetReasonCallback = DataContainer::getSignalValue(CBK_GET_LAST_RESET_REASON);
  const auto *getResetReason = std::any_cast<std::function<RestartReason()>>(&resetReasonCallback);
  const auto reason = getResetReason && *getResetReason ? (*getResetReason)() : RestartReason::Unknown;
  client.print("<label>Last reset reason:<input value=\"");
  client.print(restartReasonLabel(reason));
  client.println("\" type=\"text\" disabled></label>");

  client.println("<label>Build info:<input value=\"");
  client.println("Time: [" BUILD_TIMESTAMP "], Git: [" BUILD_GITHASH "], Version: [" BUILD_VERSION "], Author: [" DEVELOPER "]");
  client.println("\" type=\"text\" disabled></label>");
  if (currentConfig.isRcServer)
  {
    const auto callback = DataContainer::getSignalValue(CBK_GET_KNOWN_REMOTE_NODE_COUNT);
    const auto *getCount = std::any_cast<std::function<size_t()>>(&callback);
    const size_t count = getCount && *getCount ? (*getCount)() : 0;
    client.println("<div class=\"remote-layout-row\">");
    client.printf("<label>Known remote nodes:<input id=\"knownRemoteNodeCount\" value=\"%u\" type=\"text\" disabled></label>\n",
                  static_cast<unsigned>(count));
    client.printf("<button type=\"button\" class=\"maintenance-button danger\" id=\"resetRemoteLayout\"%s>Reset remote layout</button>\n",
                  count != 0 && secAccessLevel >= e_ACCESS_LEVEL_SERVICE_MODE ? "" : " disabled");
    client.println("</div>");
    client.println("<p id=\"remoteLayoutMessage\" class=\"settings-note\" role=\"status\" hidden></p>");
  }
  client.println("</div>");

  const auto rfValue = DataContainer::getSignalValue(SIG_RF_BUTTONS_CTRL_API);
  const auto rfStatus = readRfButtonsStatus(std::any_cast<RFButtonsControlAPI>(&rfValue));
  client.println("<hr class=\"custom-hr\">");
  client.println("<div class=\"settings-card\">");
  client.println("<div class=\"header\">RF Buttons</div>");
  client.printf("<label>Known RF buttons:<input id=\"rfButtonCount\" value=\"%u\" type=\"text\" disabled></label>\n",
                static_cast<unsigned>(rfStatus.count));
  client.printf("<label>Learning status:<input id=\"rfLearningStatus\" value=\"%s\" type=\"text\" disabled></label>\n",
                rfStatus.available ? (rfStatus.learning ? "Learning" : "Idle") : "Unavailable");
  client.printf("<button type=\"button\" class=\"maintenance-button\" id=\"rfStartLearning\"%s>Start RF Learning</button>\n",
                rfStatus.available && !rfStatus.learning ? "" : " disabled");
  client.printf("<button type=\"button\" class=\"maintenance-button danger\" id=\"rfClearButtons\"%s>Clear all RF buttons</button>\n",
                rfStatus.available && rfStatus.count != 0 ? "" : " disabled");
  client.println("<p id=\"rfActionMessage\" class=\"settings-note\" role=\"status\" hidden></p>");
  client.println("</div>");

  client.println("<hr class=\"custom-hr\">");
  client.println("<div class=\"settings-section-title\">Configuration pages</div>");

  /* display room settings only if there are devices already configured */
  std::vector<DeviceDescription>  deviceCollection = std::any_cast<std::vector<DeviceDescription>>(DataContainer::getSignalValue(SIG_DEVICE_COLLECTION));

  if(currentConfig.isRcServer){
    client.println("<div class=\"settings-menu-section\"><div class=\"settings-menu-title\">Network</div>");
    client.println("<div class=\"button-link\" onclick=\"goToNetIns()\">Network inspection</div>");
    client.println("<div class=\"button-link\" onclick=\"goToDisplayDevices()\">Display terminals</div>");
    client.println("</div>");
  }

  client.println("<div class=\"settings-menu-section\"><div class=\"settings-menu-title\">Hardware setup</div>");
  if(deviceCollection.size() > 0){
    /* Room mapping button */
    client.println("<div class=\"button-link\" onclick=\"goToRoomSettings()\">Room settings</div>");
  }
  if(secAccessLevel >= e_ACCESS_LEVEL_SERVICE_MODE){
    client.println("<div class=\"button-link\" onclick=\"goToDevicesManagement()\">Devices management</div>");
  }
  client.println("</div>");

  if(currentConfig.isRcServer){
    client.println("<div class=\"settings-menu-section\"><div class=\"settings-menu-title\">Events configuration</div>");
    client.println("<div class=\"last-event-box\" style=\"margin:6px 0 10px;font-size:.9em\"><b>Last event:</b> <span id=\"lastEventId\">-</span> "
                   "<span id=\"lastEventSource\"></span> <span id=\"lastEventTime\" style=\"opacity:.7\"></span></div>");
    client.println("<div class=\"button-link\" onclick=\"digitalBtn()\">Digital Events</div>");
    client.println("<div class=\"button-link\" onclick=\"unmappedEvents()\">Unmapped events</div>");
    client.println("<div class=\"button-link\" onclick=\"rtcEvents()\">RTC Events</div>");
    client.println("<div class=\"button-link\" onclick=\"enablingConditions()\">Enabling Conditions</div>");
    client.println("</div>");
  }

  if (currentConfig.isRcServer || rfStatus.available)
  {
    client.println(R"SCRIPT(<script>
(function(){
  const lastEventId = document.getElementById('lastEventId');
  const startButton = document.getElementById('rfStartLearning');
  const clearButton = document.getElementById('rfClearButtons');
  const remoteCount = document.getElementById('knownRemoteNodeCount');
  const resetLayoutButton = document.getElementById('resetRemoteLayout');
  const actionButtons = [startButton, clearButton, resetLayoutButton].filter(Boolean);
  let polling = false;
  let actionPending = false;
  let revision = 0;

  function render(data) {
    if (lastEventId && data.LastEventId !== undefined) {
      const none = data.LastEventId === '0';
      lastEventId.textContent = none ? 'No event received yet' : data.LastEventId;
      document.getElementById('lastEventSource').textContent = none ? '' : '(' + data.LastEventSource + ')';
      document.getElementById('lastEventTime').textContent = none ? '' : data.EventTime;
    }
    if (remoteCount && data.KnownRemoteNodeCount !== undefined) {
      remoteCount.value = data.KnownRemoteNodeCount;
      resetLayoutButton.disabled = data.KnownRemoteNodeCount === 0;
    }
    if (data.RfButtonCount === undefined) return;
    document.getElementById('rfButtonCount').value = data.RfButtonCount;
    document.getElementById('rfLearningStatus').value = data.RfAvailable ?
      (data.RfLearningActive ? 'Learning' : 'Idle') : 'Unavailable';
    startButton.disabled = !data.RfAvailable || data.RfLearningActive;
    clearButton.disabled = !data.RfAvailable || data.RfButtonCount === 0;
  }

  async function refreshStatus() {
    if (polling || actionPending || document.hidden) return;
    const requestRevision = revision;
    polling = true;
    try {
      const data = await (await fetch('/lastDigitalEvent', {cache: 'no-store'})).json();
      if (requestRevision === revision) render(data);
    } catch (e) {
    } finally {
      polling = false;
    }
  }

  async function runSettingsAction(action) {
    if (actionPending) return;
    const resettingLayout = action === 'remoteLayout=reset';
    const message = document.getElementById(resettingLayout ? 'remoteLayoutMessage' : 'rfActionMessage');
    const failure = resettingLayout ? 'Could not reset the remote layout.' : 'RF button request failed.';
    actionPending = true;
    ++revision;
    const previousDisabled = actionButtons.map(button => button.disabled);
    actionButtons.forEach(button => button.disabled = true);
    message.hidden = true;
    try {
      const data = await (await fetch('/lastDigitalEvent?' + action, {method: 'POST'})).json();
      render(data);
      if (!data.ok) {
        message.textContent = data.error || failure;
        message.hidden = false;
      } else if (resettingLayout) {
        clearInterval(statusTimer);
        actionButtons.forEach(button => button.disabled = true);
        message.textContent = 'Master node is restarting.';
        message.hidden = false;
      }
      if (data.RfButtonCount === undefined) {
        actionButtons.forEach((button, index) => button.disabled = previousDisabled[index]);
      }
    } catch (e) {
      actionButtons.forEach((button, index) => button.disabled = previousDisabled[index]);
      message.textContent = failure;
      message.hidden = false;
    } finally {
      actionPending = false;
    }
  }

  startButton.addEventListener('click', () => runSettingsAction('rf=start'));
  clearButton.addEventListener('click', () => showMessage('Clear all known RF buttons?', () => {
    hidePopup('popup-overlay', 'popup-content');
    runSettingsAction('rf=clear');
  }));
  if (resetLayoutButton) {
    resetLayoutButton.addEventListener('click', () => showMessage(
      'Reset the remote node layout and restart the master? This can invalidate HCS network settings, including automated events and button mappings.',
      () => {
        hidePopup('popup-overlay', 'popup-content');
        runSettingsAction('remoteLayout=reset');
      }
    ));
  }
  refreshStatus();
  const statusTimer = setInterval(refreshStatus, 1000);
})();
</script>)SCRIPT");
  }

  if(secAccessLevel >= e_ACCESS_LEVEL_SERVICE_MODE){
    client.println("<hr class=\"custom-hr\">");
    client.println("<div class=\"settings-card\">");
    client.println("<div class=\"settings-section-title\">Maintenance</div>");

    /* Temporary disabled */
    // client.println("<div class=\"button-link\" onclick=\"downloadDeviceConfiguration()\">Download config file</div>");
    // client.println("<div class=\"button-link\" onclick=\"uploadConfigFile()\">Load configuration file</div>");
    // client.println("<hr class=\"custom-hr\">");

  /* Reboot button*/
  client.println("<div class=\"maintenance-button restart-button\" onclick=\"showMessage('You really want to reboot this device?', resetDevice)\">Restart</div>");
  
    /* Clear all settings */
  client.println("<div class=\"maintenance-button danger\" onclick=\"showMessage('Clear all node settings, including Wi-Fi credentials, and restart?', massErase)\">Restore default</div>");
  client.println("<div class=\"maintenance-button update-button\" onclick=\"softwareUpdate()\">Software Update</div>");
    client.println("</div>");
  }

  /* Common HTML tags closure */
  client.println("</form></div>");

  /* Display return button */
  client.println("<br><a href=\"http://"+ipAddressString+"\" class=\"button\">Home page</a><br>");

}

void HomeLightHttpServer::printSlotsConfigPage(WiFiClient& client)
{
  client.println("<div class=\"wrapper\">\
        <div class=\"header\">Node Local Configuration</div>");


  ConfigSlotsDataType cfgSlots = std::any_cast<ConfigSlotsDataType>(DataContainer::getSignalValue(SIG_CONFIG_SLOTS));
  // ConfigSlotsDataType cfgSlots;
  // Logger::log("HTTPServer//:Printing config slots:");
  // for(auto& slot: cfgSlots.slots){
  //   slot.print();
  // }

  uint8_t slotIdx = 1;
  for(auto& slot : cfgSlots.slots)
  {
    generateConfigSlotUi(slotIdx, slot, client);
    slotIdx++;
  }

  client.println("<button class=\"button\" id=\"confirmationButton\" onclick=\"showMessage('Do you wanna change node devices configuration?\
   GPIO pin setup will be loaded according to options selected on this page.', createConfigurationStringJson);\">Save config</button>");
  client.println("<a href=\"/config\" class=\"button\">Config Page</a><br>");


  client.println("</div>");
}


/*** CONSTANT HANDLERS */
/** parameterized requests */ 


void HomeLightHttpServer::pending(WiFiClient& client){
  client.println("Loading, please wait . . . ");
  client.println("<meta http-equiv='refresh' content='1; url=http://"+ ipAddressString +"'>");
}
