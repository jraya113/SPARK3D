# services/ai

Provider-agnostic LLM client supporting both cloud APIs and local inference backends (Ollama / `llama.cpp`).

**Status: experimental.** The app does not use this yet; only the tests do.

- **Boundary**: Clean interface abstraction decoupled from `/core` geometry internals and UI widgets.
- **Policy**: Never commit API keys, model weights, or vendored inference SDK binaries.
- **Models**: `LlmConfig::model` is required for every provider except `llama.cpp`. There is no built-in default, because providers retire model names.
- **Keys**: API keys are sent in request headers, never in the URL, and only over https or to this computer.
