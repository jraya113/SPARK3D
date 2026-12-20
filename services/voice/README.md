# services/voice

Speech-to-text abstraction layer centered on `ISpeechToTextProvider`, with implementations for the Wispr Flow API and local `whisper.cpp`.

- **Boundary**: Clean interface boundary decoupled from `/core` and UI layers.
- **Policy**: Never commit voice models, API credentials, or vendored upstream sources.
