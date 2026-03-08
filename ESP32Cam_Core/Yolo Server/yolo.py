from ultralytics import YOLO
import cv2
import numpy as np
import requests
import time

CAM_HOST = "10.246.60.60"
STREAM_URL = f"http://{CAM_HOST}/stream"
FRAME_URL = f"http://{CAM_HOST}/frame.jpg"


def draw_detections(model, frame):
    frame = cv2.resize(frame, (640, 480))
    frame_rgb = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
    results = model(frame_rgb, verbose=False)

    for r in results:
        for box in r.boxes:
            x1, y1, x2, y2 = map(int, box.xyxy[0])
            conf = float(box.conf[0])
            cls = int(box.cls[0])
            label = model.names.get(cls, "Unknown")

            cv2.rectangle(frame, (x1, y1), (x2, y2), (0, 255, 0), 2)
            text = f"{label} {conf:.2f}"
            y_text = max(y1 - 10, 20)
            cv2.putText(
                frame,
                text,
                (x1, y_text),
                cv2.FONT_HERSHEY_SIMPLEX,
                0.6,
                (0, 255, 0),
                2,
            )
    return frame


def get_frame_poll():
    try:
        r = requests.get(FRAME_URL, timeout=2)
        if r.status_code != 200:
            return None
        arr = np.frombuffer(r.content, dtype=np.uint8)
        return cv2.imdecode(arr, cv2.IMREAD_COLOR)
    except Exception:
        return None


model = YOLO("yolo11n.pt")
cap = cv2.VideoCapture(STREAM_URL)
use_poll_fallback = False
fail_count = 0

if not cap.isOpened():
    print("Stream open failed. Switching to /frame.jpg polling mode.")
    use_poll_fallback = True

while True:
    frame = None

    if not use_poll_fallback:
        ret, frame = cap.read()
        if not ret or frame is None:
            fail_count += 1
            if fail_count >= 8:
                print("Stream stalled. Switching to /frame.jpg polling mode.")
                use_poll_fallback = True
                cap.release()
            time.sleep(0.03)
            continue
        fail_count = 0
    else:
        frame = get_frame_poll()
        if frame is None:
            print("No frame from /frame.jpg")
            time.sleep(0.2)
            continue

    frame = draw_detections(model, frame)
    cv2.imshow("YOLO Object Detection", frame)
    if cv2.waitKey(1) & 0xFF == ord("q"):
        break

if cap is not None:
    cap.release()
cv2.destroyAllWindows()
