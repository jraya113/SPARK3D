# services/voice

Speech in, commands out. Runs on the computer itself, so no sound leaves it.

- `audio.hpp`: `AudioConverter` turns any microphone sound into 16 kHz mono, `PhraseDetector` cuts it into phrases.
- `speech_to_text.hpp`: `ISpeechToTextProvider`, with `WhisperCppProvider` (whisper.cpp). `WisprFlowProvider` is only a placeholder: `IsAvailable()` returns false and it always reports an error.
- `spoken_command.hpp`: `ParseSpeech` turns words into commands by fixed rules, without a language model. `ui/desktop` carries them out.

- **Boundary**: headless, no Qt, no `/core` and no UI. The microphone itself is opened in `ui/desktop`.
- **Policy**: never commit voice models, API credentials, or vendored upstream sources. The model is pinned in `tools-manifest.json`.
