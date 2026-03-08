from flask import Flask, request, Response
import subprocess
import os

app = Flask(__name__)

PIPER_PATH = r"C:\Users\shovi\Downloads\piper\piper.exe"
MODEL_PATH = r"C:\Users\shovi\Downloads\piper\voices\en_US-lessac-high.onnx"
# >1.0 = slower speech, <1.0 = faster speech
LENGTH_SCALE = "1.25"

@app.route("/tts", methods=["POST"])
def tts():
    text = request.data.decode("utf-8").strip()

    if not text:
        return "No text", 400

    print("Speaking:", text)

    def generate():
        process = subprocess.Popen(
            [
                PIPER_PATH,
                "-m", MODEL_PATH,
                "--output-raw",  # Native 22050 Hz
                "--length_scale", LENGTH_SCALE
                                
            ],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL
        )

        process.stdin.write(text.encode("utf-8"))
        process.stdin.close()

        while True:
            chunk = process.stdout.read(4096)
            if not chunk:
                break
            yield chunk

        process.wait()

    return Response(generate(), mimetype="application/octet-stream")

if __name__ == "__main__":
    app.run(host="0.0.0.0", port=6000)
