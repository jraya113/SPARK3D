#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// Runs Renode, which simulates the processor of a chip, and speaks its protocol for outside
/// control. Every failure is a std::runtime_error.
///
/// Renode connects to this program and not the other way around, because the server in Renode
/// would accept connections from other computers.
class RenodeLink {
public:
    using Bytes = std::vector<std::uint8_t>;

    /// Starts Renode with a script and waits until it has run and has connected.
    RenodeLink(const std::filesystem::path& program, const std::filesystem::path& script);
    /// Stops Renode.
    ~RenodeLink();
    RenodeLink(const RenodeLink&) = delete;
    RenodeLink& operator=(const RenodeLink&) = delete;

    void RunFor(double seconds);
    void RunScript(const std::filesystem::path& script);

    /// 32-bit registers that follow each other.
    [[nodiscard]] std::vector<std::uint32_t> Read(std::uint32_t address, std::uint32_t count);
    void Write(std::uint32_t address, std::uint32_t value);

    /// Numbers for the parts of the chip, from their names in the description for Renode.
    [[nodiscard]] int Port(std::string_view name);
    [[nodiscard]] int Converter(std::string_view name);
    void SetPin(int port, int bit, bool isHigh);
    void SetVolts(int converter, int channel, double volts);

    /// Answers for the registers of a part of the chip.
    struct Registers {
        std::function<std::uint32_t(std::uint32_t address)> read;
        std::function<void(std::uint32_t address, std::uint32_t value)> write;
    };
    void AnswerFor(std::string_view name, Registers registers);

private:
    struct Process;

    Bytes Ask(int command, const Bytes& data);
    int Find(int command, std::string_view name);
    /// Reads a message and returns true, with its content, when it answers the last question. A question from Renode is answered at once.
    bool Receive(Bytes& data);
    Bytes AnswerTo(int command, std::span<const std::uint8_t> data);
    void Send(std::uint16_t id, int command, int type, const Bytes& data);
    void ReadAll(std::uint8_t* to, std::size_t count);

    std::unique_ptr<Process> process_;
    std::uintptr_t socket_ = 0;
    bool isConnected_ = false;
    std::uint16_t lastId_ = 0;
    int machine_ = 0;
    int bus_ = 0;
    std::vector<Registers> answers_;
};
