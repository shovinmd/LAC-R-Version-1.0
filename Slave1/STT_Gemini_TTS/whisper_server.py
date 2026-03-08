from flask import Flask, request, jsonify
from faster_whisper import WhisperModel
import tempfile
import os
import time
import traceback

app = Flask(__name__)

print("Loading Whisper model...")
model = WhisperModel(
    "base",              # use base if you want better accuracy
    device="cpu",
    compute_type="int8"
)
print("Model loaded!")

@app.route("/transcribe", methods=["POST"])
def transcribe():

    if not request.data:
        return jsonify({"error": "No audio received"}), 400

    start = time.time()

    with tempfile.NamedTemporaryFile(delete=False, suffix=".wav") as tmp:
        tmp.write(request.data)
        temp_path = tmp.name

    try:
        segments, info = model.transcribe(
            temp_path,
            beam_size=1,
            language="en"
        )
    except Exception as e:
        os.remove(temp_path)
        print("Transcribe error:", str(e))
        traceback.print_exc()
        return jsonify({"error": str(e)}), 500

    text = ""
    for segment in segments:
        text += segment.text.strip() + " "

    os.remove(temp_path)

    elapsed = round(time.time() - start, 2)

    print("Transcription:", text.strip())
    print("Processing time:", elapsed, "seconds")

    return jsonify({
        "text": text.strip(),
        "time": elapsed
    })

if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000)
