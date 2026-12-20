# services/ai

Provider-agnostic LLM client supporting both cloud APIs and local inference backends (Ollama / `llama.cpp`).

- **Boundary**: Clean interface abstraction decoupled from `/core` geometry internals and UI widgets.
- **Policy**: Never commit API keys, model weights, or vendored inference SDK binaries.
