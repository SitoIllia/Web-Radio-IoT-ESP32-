#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiManager.h>
#include <PubSubClient.h>
#include <VS1053.h>
#include <ESP32_VS1053_Stream.h>

#define SPI_CLK_PIN   5
#define SPI_MISO_PIN  19
#define SPI_MOSI_PIN  18

#define VS1053_CS     32
#define VS1053_DCS    33
#define VS1053_DREQ   15

#define SCI_BASS      0x02
#define SCI_MODE      0x00

// Configuration du Broker MQTT HiveMQ
const char* mqtt_server = "broker.hivemq.com";
const int mqtt_port = 1883;

WiFiClient espClient;
PubSubClient mqtt(espClient);

ESP32_VS1053_Stream stream;
VS1053 baldram(VS1053_CS, VS1053_DCS, VS1053_DREQ);

int volume = 85;

uint8_t trebleFreq = 2;
int8_t  trebleGain = 0;
uint8_t bassFreq = 15;
uint8_t bassGain = 0;
uint8_t spatialMode = 0;

bool manualMode = false;
bool playing = true;

const char* stations[] = {
  "http://icecast.radiofrance.fr/mouv-midfi.mp3",
  "http://icecast.radiofrance.fr/fip-midfi.mp3",
  "http://icecast.skyrock.net/s/natio_mp3_128k",
  "http://icecast.radiofrance.fr/franceinfo-midfi.mp3",
  "http://ice4.somafm.com/groovesalad-128-mp3",
  "http://ice4.somafm.com/seventies-128-mp3",
  "http://radioclassique.ice.infomaniak.ch/radioclassique-high.mp3"
};

const int NB_STATIONS = sizeof(stations) / sizeof(stations[0]);

int station = 0;
String currentUrl = stations[0];

void publishState();

void updateTone() {
  int8_t tg = constrain(trebleGain, -8, 7);
  uint8_t tf = constrain(trebleFreq, 0, 15);
  uint8_t bg = constrain(bassGain, 0, 15);
  uint8_t bf = constrain(bassFreq, 0, 15);

  uint16_t reg = ((tg & 0x0F) << 12) |
                 ((tf & 0x0F) << 8) |
                 ((bg & 0x0F) << 4) |
                 (bf & 0x0F);

  baldram.writeRegister(SCI_BASS, reg);
}

void resetTone() {
  trebleFreq = 2;
  trebleGain = 0;
  bassFreq = 15;
  bassGain = 0;
  updateTone();
}

void updateSpatial() {
  uint16_t mode = baldram.readRegister(SCI_MODE);

  mode &= ~(1 << 4);
  mode &= ~(1 << 7);

  if (spatialMode == 1) {
    mode |= (1 << 4);
  }
  if (spatialMode == 2) {
    mode |= (1 << 7);
  }
  if (spatialMode == 3) {
    mode |= (1 << 4);
    mode |= (1 << 7);
  }

  baldram.writeRegister(SCI_MODE, mode);
}

void setVolumeSafe(int newVolume) {
  volume = constrain(newVolume, 0, 100);
  baldram.setVolume(volume);

  Serial.print("Volume : ");
  Serial.println(volume);

  publishState();
}

void connectUrl(String url) {
  stream.stopSong();

  currentUrl = url;
  playing = true;

  Serial.print("Connexion URL : ");
  Serial.println(currentUrl);

  stream.connectToHost(currentUrl.c_str());

  // On envoie l'URL à l'application dès qu'on s'y connecte
  if (mqtt.connected()) {
    mqtt.publish("esp32/zaza/out/station_info", currentUrl.c_str(), true);
  }

  publishState();
}

void connectStation() {
  manualMode = false;
  currentUrl = stations[station];
  connectUrl(currentUrl);
}

void stopRadio() {
  stream.stopSong();
  playing = false;

  Serial.println("Radio stoppee");
  if (mqtt.connected()) {
    mqtt.publish("esp32/zaza/out/station_info", "Radio Stoppée", true);
  }

  publishState();
}

void handleCommand(char c) {
  if (c == 'n') {
    station++;
    if (station >= NB_STATIONS) station = 0;
    connectStation();
  }

  if (c == 'v') {
    station--;
    if (station < 0) station = NB_STATIONS - 1;
    connectStation();
  }

  if (c == '+') setVolumeSafe(volume + 1);
  if (c == '-') setVolumeSafe(volume - 1);
  if (c == 'b') setVolumeSafe(volume + 5);
  if (c == 'y') setVolumeSafe(volume - 5);

  if (c == 'g') {
    if (bassGain < 15) { bassGain++; updateTone(); publishState(); }
  }
  if (c == 'f') {
    if (bassGain > 0) { bassGain--; updateTone(); publishState(); }
  }
  if (c == 'j') {
    if (trebleGain < 7) { trebleGain++; updateTone(); publishState(); }
  }
  if (c == 'h') {
    if (trebleGain > -8) { trebleGain--; updateTone(); publishState(); }
  }

  if (c == 'd') {
    resetTone();
    publishState();
  }

  if (c == 's') {
    spatialMode++;
    if (spatialMode > 3) spatialMode = 0;
    updateSpatial();
    publishState();
  }

  if (c == 'r') connectStation();
  if (c == 'p') stopRadio();
}

void publishState() {
  if (!mqtt.connected()) return;

  // Envoi exact sur les topics que tu as configurés dans l'application
  mqtt.publish("esp32/zaza/out/volume", String(volume).c_str(), true);
  mqtt.publish("esp32/zaza/out/bass", String(bassGain).c_str(), true);
  mqtt.publish("esp32/zaza/out/treble", String(trebleGain).c_str(), true);
  mqtt.publish("esp32/zaza/out/spatial", String(spatialMode).c_str(), true);
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String message = "";
  for (unsigned int i = 0; i < length; i++) {
    message += (char)payload[i];
  }
  message.trim();

  Serial.print("MQTT [");
  Serial.print(topic);
  Serial.print("] => ");
  Serial.println(message);

  String t = String(topic);

  // Écoute des requêtes de l'application (Dossier IN)
  if (t == "esp32/zaza/in/cmd") {
    if (message.length() > 0) handleCommand(message[0]);
  }
  else if (t == "esp32/zaza/in/url") {
    if (message.startsWith("http://") || message.startsWith("https://")) {
      manualMode = true;
      connectUrl(message);
    }
  }
  else if (t == "esp32/zaza/in/volume") {
    setVolumeSafe(message.toInt());
  }
  else if (t == "esp32/zaza/in/station") {
    int newStation = message.toInt();
    if (newStation >= 0 && newStation < NB_STATIONS) {
      station = newStation;
      connectStation();
    }
  }
  else if (t == "esp32/zaza/in/bass") {
    bassGain = constrain(message.toInt(), 0, 15);
    updateTone();
    publishState();
  }
  else if (t == "esp32/zaza/in/treble") {
    trebleGain = constrain(message.toInt(), -8, 7);
    updateTone();
    publishState();
  }
  else if (t == "esp32/zaza/in/spatial") {
    spatialMode = constrain(message.toInt(), 0, 3);
    updateSpatial();
    publishState();
  }
}

void reconnectMQTT() {
  while (!mqtt.connected()) {
    Serial.print("Connexion MQTT...");
    String clientId = "ESP32Radio-";
    clientId += String(random(0xffff), HEX);

    if (mqtt.connect(clientId.c_str())) {
      Serial.println("OK");

      // Inscription aux topics d'entrée (Dossier IN)
      mqtt.subscribe("esp32/zaza/in/cmd");
      mqtt.subscribe("esp32/zaza/in/url");
      mqtt.subscribe("esp32/zaza/in/volume");
      mqtt.subscribe("esp32/zaza/in/station");
      mqtt.subscribe("esp32/zaza/in/bass");
      mqtt.subscribe("esp32/zaza/in/treble");
      mqtt.subscribe("esp32/zaza/in/spatial");

      publishState();
    } else {
      Serial.print("Echec MQTT : ");
      Serial.println(mqtt.state());
      delay(3000);
    }
  }
}

void setupWifiManager() {
  WiFiManager wm;
  bool res = wm.autoConnect("ModuleRadioInternet", "password");
  if (!res) ESP.restart();
  WiFi.setSleep(false);
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("V_PGM_8_ZAZA");
  Serial.println("Version Finale - Topics OUT synchronises");

  setupWifiManager();

  mqtt.setServer(mqtt_server, mqtt_port);
  mqtt.setCallback(mqttCallback);

  SPI.begin(SPI_CLK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN);

  if (!stream.startDecoder(VS1053_CS, VS1053_DCS, VS1053_DREQ)) {
    Serial.println("Erreur VS1053");
    while (1);
  }

  baldram.begin();
  baldram.switchToMp3Mode();
  baldram.setVolume(volume);

  resetTone();
  updateSpatial();

  reconnectMQTT();
  connectStation();
}

void loop() {
  if (!mqtt.connected()) reconnectMQTT();
  
  mqtt.loop();
  stream.loop();

  if (Serial.available()) {
    char c = Serial.read();
    handleCommand(c);
  }
}

// Extraction et envoi vers le topic "station_info"
void audio_showstation(const char* info) {
  Serial.print("Station : ");
  Serial.println(info);
  if (mqtt.connected()) {
    mqtt.publish("esp32/zaza/out/station_info", info, true);
  }
}

void audio_showstreamtitle(const char* info) {
  Serial.print("Titre : ");
  Serial.println(info);
  if (mqtt.connected()) {
    // Si la radio envoie le titre du morceau, ça remplacera l'affichage dans l'app
    mqtt.publish("esp32/zaza/out/station_info", info, true);
  }
}

void audio_eof_stream(const char* info) {
  Serial.print("Fin : ");
  Serial.println(info);
}