import cv2 as cv
import time
import threading
import paho.mqtt.client as mqtt
from ultralytics import YOLO
from flask import Flask, Response

# --- 1. GLOBAL VARIABLES FOR STREAMING ---
output_frame = None
lock = threading.Lock()
app = Flask(__name__)

# --- 2. MQTT CONFIGURATION ---
broker_ip = 'localhost'
broker_port = 1883

light_state_topic = 'light_state'
heartbeat_topic = 'heartbeat'

# Initialize MQTT Client
mqttc = mqtt.Client()

# Latency Callback
def on_message(client, userdata, message):
    now_ms = int(time.time() * 1000)
    returned_timestamp = int(message.payload.decode())
    latency_ms = now_ms - returned_timestamp
    print(f"Latency: {latency_ms} ms")

mqttc.on_message = on_message
mqttc.connect(broker_ip, broker_port, 60)
mqttc.subscribe("latency_reply")
mqttc.loop_start()

# --- 3. FLASK STREAMING FUNCTIONS ---
def generate_frames():
    """Reads the global frame and yields it to the web browser."""
    global output_frame, lock
    while True:
        with lock:
            if output_frame is None:
                continue
            # Encode frame to JPEG
            (flag, encodedImage) = cv.imencode(".jpg", output_frame)
            if not flag:
                continue
        
        # Yield the output frame in byte format
        yield(b'--frame\r\n' b'Content-Type: image/jpeg\r\n\r\n' + 
              bytearray(encodedImage) + b'\r\n')

@app.route("/video_feed")
def video_feed():
    """Route for the video stream."""
    return Response(generate_frames(),
                    mimetype="multipart/x-mixed-replace; boundary=frame")

def start_flask():
    """Starts the web server on a separate thread."""
    # host='0.0.0.0' makes it accessible to other devices on the network
    app.run(host="0.0.0.0", port=8000, debug=False, use_reloader=False)

# --- 4. MAIN APPLICATION LOGIC ---
if __name__ == '__main__':
    # Start the Flask web server in a background thread
    t = threading.Thread(target=start_flask)
    t.daemon = True
    t.start()
    
    print("--- System Started ---")
    print("Video Stream available at: http://localhost:8000/video_feed")

    # Camera Setup
    cap = cv.VideoCapture(0)
    if not cap.isOpened():
        print("Cannot open camera")
        exit()

    # Load YOLO Model ONCE (Moved outside loop for performance)
    print("Loading YOLO model...")
    yolo_model = YOLO('yolo12n.pt') 
    print("Model loaded.")

    # Logic Variables
    last_light_state = "OFF"
    frames_with_people = 0
    frames_without_people = 0
    heartbeat_val = 0
    on_threshold = 3
    off_threshold = 15

    while True:
        ret, frame = cap.read()
        if not ret:
            print("Camera disconnected.")
            break

        # --- YOLO DETECTION ---
        results = yolo_model.track(frame, persist=True, classes=[0], verbose=False)
        people_in_frame = False

        if results[0].boxes.id is not None:
            people_in_frame = True

        # --- LIGHT LOGIC ---
        if people_in_frame:
            frames_with_people += 1
            frames_without_people = 0
        else:
            frames_with_people = 0
            frames_without_people += 1

        # Turn ON
        if frames_with_people >= on_threshold and last_light_state == "OFF":
            last_light_state = "ON"
            mqttc.publish(light_state_topic, last_light_state)
            print("Light ON")

        # Turn OFF
        if frames_without_people >= off_threshold and last_light_state == "ON":
            last_light_state = "OFF"
            mqttc.publish(light_state_topic, last_light_state)
            print("Light OFF")

        # --- HEARTBEAT ---
        if heartbeat_val >= 15:
            heartbeat_val = 0
            mqttc.publish(heartbeat_topic, ".")
            send_time_ms = int(time.time() * 1000)
            mqttc.publish("latency_ping", str(send_time_ms))
        else:
            heartbeat_val += 1

        # --- DRAWING BOXES ---
        for box in results[0].boxes:
            x1, y1, x2, y2 = map(int, box.xyxy[0])
            cls = int(box.cls[0])

            if cls == 0:
                cv.rectangle(frame, (x1, y1), (x2, y2), (0, 255, 0), 2)
                cv.putText(frame, "Person", (x1, y1 - 10),
                           cv.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 0), 2)

        # --- UPDATE STREAM ---
        # Copy the processed frame (with boxes) to the global variable
        with lock:
            output_frame = frame.copy()

        # Optional: Local Window
        cv.imshow('Camera Frame', frame)

        if cv.waitKey(1) == ord('q'):
            break

    # Cleanup
    cap.release()
    cv.destroyAllWindows()
    mqttc.loop_stop()
    mqttc.disconnect()