#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

WiFiClient espClient; // Wifi TCP client (for connection)
PubSubClient client(espClient); // Pass the wifi client to an MQTT client

// Connecting to wifi router
const char* ssid = "";
const char* password = "";

// MQTT setup
const char* mqtt_ip = "";
const int mqtt_port = 1883;
const char* mqtt_light_state_topic = "light_state";
const char* mqtt_heartbeat_topic = "heartbeat";

// Pins
const int ledPin = 5;
const int ldrPin = A0;

// Variables for code logic
bool camera_alive = true;
bool previous_camera_alive = true;
bool light_on = false;
unsigned long last_heartbeat = 0;
int dark_threshold = 750;
String light_toggle_mode = "auto";

// Web stats
StaticJsonDocument<200> stat_json;
String display_light_state = "OFF";

// Wifi function
void connect_to_wifi() {
  delay(10); // Let ESP finish booting up before attempting connection

  Serial.print("Connecting to ");
  Serial.print(ssid);

  WiFi.begin(ssid, password); // Attempt connection

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("Wi-Fi Successfully Connected!");
}

// MQTT functions
void connect_to_mqtt() {
  while(!client.connected()){
    Serial.println("Connecting to MQTT...");

    if (client.connect("ESP8266_Node")) {
      Serial.println("MQTT Successfully Connected");

      // Subscribe to topics for light state and heartbeat from AI node
      client.subscribe(mqtt_light_state_topic);
      client.subscribe(mqtt_heartbeat_topic);

      // Web controls
      client.subscribe("custom_threshold");
      client.subscribe("toggle_mode");

      // RTT latency testing
      client.subscribe("latency_ping");

    } else {
      Serial.println("Failed to connect");
      Serial.println("Retrying in 5 seconds");

      delay(5000);

    }
  }
}

void mqtt_callback(char* topic, byte* payload, unsigned int length) {

  // Rebuilding payload from byte array to a string
  String message;
  for (int i = 0; i < length; i++) {
    message += (char)payload[i];
  }

  // Optional debugging printing for messages
  //Serial.print("MQTT Message received: ");
  //Serial.println(message);

  // Changing the state of the light
  if(strcmp(topic, mqtt_light_state_topic) == 0){

    if(message == "ON"){
      light_on = true;
    } else if(message == "OFF"){
      light_on = false;
    }
  // Checking if the camera has been disconnected from the system
  } else if(strcmp(topic, mqtt_heartbeat_topic) == 0){
    last_heartbeat = millis();
    camera_alive = true;
  } else if(strcmp(topic, "latency_ping") == 0){
    char reply[length + 1];          
    memcpy(reply, payload, length);  
    reply[length] = '\0';            

    client.publish("latency_reply", reply);
  } else if(strcmp(topic, "custom_threshold") == 0){
    dark_threshold = message.toInt();
  } else if(strcmp(topic, "toggle_mode") == 0){
    light_toggle_mode = message;
  }

}

// Main logic
void setup() {
  Serial.begin(115200); 

  // Setting the ledPin as an output and defining default value
  pinMode(ledPin, OUTPUT);
  digitalWrite(ledPin, LOW);

  // Connect to wifi and setup MQTT
  connect_to_wifi();
  client.setServer(mqtt_ip, mqtt_port);
  client.setCallback(mqtt_callback);
  client.setKeepAlive(60);
}

void loop() {
  
  // MQTT setup in every loop
  if (!client.connected()) {
    connect_to_mqtt();
  }
  client.loop();

  // Checking if camera is still connected
  const unsigned long curr_time = millis();

  if((curr_time - last_heartbeat) > 5000){
    camera_alive = false;
  } else{
    camera_alive = true;
  }

  if (camera_alive != previous_camera_alive) {
    if (!camera_alive) {
      Serial.println("No response in 5 seconds, camera disconnected...");
      light_on = false; // Make sure it goes false (no people), because the system can't detect people when the cam is off

      // Delay to switch
      Serial.print("Delay: ");
      Serial.println(curr_time - last_heartbeat);
    } else {
      Serial.println("Camera connected!");
    }
  }

  previous_camera_alive = camera_alive;

  // Reading LDR value
  int light_level = analogRead(ldrPin);

  // Checking if light levels are dark
  bool is_dark = (light_level > dark_threshold);

  // Light state logic

  // Auto mode
  if(light_toggle_mode == "auto"){
    if(camera_alive){

      // Takes signals from LDR and camera node
      if (light_on && is_dark){
        display_light_state = "ON";
        digitalWrite(ledPin, HIGH);
      } else{
        display_light_state = "OFF";
        digitalWrite(ledPin, LOW);
      }

    } else{

      // Takes signals only from LDR
      if (is_dark){
        display_light_state = "ON";
        digitalWrite(ledPin, HIGH);
      } else{
        display_light_state = "OFF";
        digitalWrite(ledPin, LOW);
      }

    }
  } else if (light_toggle_mode == "manual_on"){
    display_light_state = "ON";
    digitalWrite(ledPin, HIGH);
  } else if (light_toggle_mode == "manual_off"){
    display_light_state = "OFF";
    digitalWrite(ledPin, LOW);
  }

  stat_json["light_state"] = display_light_state;
  stat_json["ambient_light"] = light_level;
  stat_json["human_present"] = light_on;
  stat_json["environment_dark"] = is_dark;

  String payload;
  serializeJson(stat_json, payload);

  client.publish("telemetry", payload.c_str());

  delay(200);
  
}
