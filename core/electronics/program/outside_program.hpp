#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

/// Another program that simulates a chip, and the connection with it. Every failure is a
/// std::runtime_error.
///
/// The program connects to this one and not the other way around, so nothing accepts connections
/// from other computers.
class OutsideProgram {
public:
#ifdef _WIN32
    using Arguments = std::vector<std::wstring>;
#else
    using Arguments = std::vector<std::string>;
#endif

    /// Waits for a connection from now on. The name is for messages.
    explicit OutsideProgram(std::string name);
    /// Stops the program.
    ~OutsideProgram();
    OutsideProgram(const OutsideProgram&) = delete;
    OutsideProgram& operator=(const OutsideProgram&) = delete;

    /// Where the program has to connect to. Only before Start.
    [[nodiscard]] int Port() const;
    /// Starts the program and waits until it has connected. `failure` tells the person why it may not.
    void Start(const std::filesystem::path& program, const Arguments& arguments, const std::filesystem::path& folder, const std::string& failure);

    void Send(std::span<const std::uint8_t> message);
    /// Waits for at least one byte, and gives how many there were.
    std::size_t Read(std::uint8_t* to, std::size_t most);
    /// Sends a line of JSON and waits for the line that answers it.
    nlohmann::json Ask(const nlohmann::json& request);

private:
    struct Process;
    struct Listening;

    std::string name_;
    std::unique_ptr<Listening> listening_;
    std::unique_ptr<Process> process_;
    std::uintptr_t socket_ = 0;
    bool isConnected_ = false;
};
