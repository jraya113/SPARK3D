# services/voice

Speech-to-text abstraction layer centered on `ISpeechToTextProvider`, with a local `whisper.cpp` implementation.

**Status: experimental.** The app does not use this yet. `WisprFlowProvider` is only a placeholder: `IsAvailable()` returns false and it always reports an error.


- **Boundary**: Clean interface boundary decoupled from `/core` and UI layers.
- **Policy**: Never commit voice models, API credentials, or vendored upstream sources.
