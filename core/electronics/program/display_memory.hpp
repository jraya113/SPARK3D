// What a display shows after the commands and data that a program has sent it.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/// A display with lines of characters and the HD44780 or one of its many copies.
class TextMemory {
public:
    TextMemory(int columns, int rows) : columns_(columns), rows_(rows) { Reset(); }

    void Reset() {
        memory_.fill(' ');
        address_ = 0;
        shift_ = 0;
        isOn_ = intoFont_ = false;
        moves_ = 1;
        shifts_ = false;
        isWide_ = true; // It starts with 8 wires.
        hasHalf_ = false;
        hasTwoLines_ = false;
    }

    /// The falling edge of E. With 4 wires only the upper half of `data` counts.
    void Strobe(bool isText, std::uint8_t data) {
        if (!isWide_) {
            if (!hasHalf_) {
                half_ = data & 0xF0;
                hasHalf_ = true;
                return;
            }
            hasHalf_ = false;
            data = static_cast<std::uint8_t>(half_ | data >> 4);
        }
        isText ? Write(data) : Command(data);
    }

    /// The lines as UTF-8, each with its end.
    [[nodiscard]] std::string Content() const {
        std::string out;
        for (int row = 0; row < rows_; ++row) {
            for (int column = 0; column < columns_; ++column) {
                const bool isVisible = isOn_ && (row == 0 || hasTwoLines_);
                // The third and fourth line continue the first two.
                const int start = row % 2 * kLine + (row / 2) * columns_ + column;
                const int line = row % 2 * kLine;
                const int at = line + (start - line + shift_ + kLine) % kLine;
                out += isVisible ? Letter(memory_[static_cast<std::size_t>(at)]) : " ";
            }
            out += '\n';
        }
        return out;
    }

private:
    static constexpr int kLine = 40; // Characters in the memory of a line

    void Command(std::uint8_t c) {
        if (c & 0x80) {
            const int address = c & 0x7F;
            address_ = std::min(address >= 0x40 ? address - 0x40 + kLine : std::min(address, hasTwoLines_ ? kLine - 1 : 2 * kLine - 1), 2 * kLine - 1);
            intoFont_ = false;
        } else if (c & 0x40) {
            intoFont_ = true;
        } else if (c & 0x20) {
            isWide_ = c & 0x10;
            hasTwoLines_ = c & 0x08;
        } else if (c & 0x10) {
            const int step = c & 0x04 ? 1 : -1;
            if (c & 0x08) {
                Shift(-step);
            } else {
                Move(step);
            }
        } else if (c & 0x08) {
            isOn_ = c & 0x04;
        } else if (c & 0x04) {
            moves_ = c & 0x02 ? 1 : -1;
            shifts_ = c & 0x01;
        } else if (c & 0x03) {
            if (c == 1) {
                memory_.fill(' ');
                moves_ = 1;
            }
            address_ = 0;
            shift_ = 0;
            intoFont_ = false;
        }
    }

    void Write(std::uint8_t c) {
        if (intoFont_) {
            return; // The shapes of its own characters are not kept.
        }
        memory_[static_cast<std::size_t>(address_)] = c;
        Move(moves_);
        if (shifts_) {
            Shift(moves_);
        }
    }

    void Move(int step) { address_ = (address_ + step + 2 * kLine) % (2 * kLine); }
    void Shift(int step) { shift_ = (shift_ + step + kLine) % kLine; }

    static std::string Letter(std::uint8_t c) {
        switch (c) {
            case 0x5C: return "¥";
            case 0x7E: return "→";
            case 0x7F: return "←";
            case 0xDF: return "°";
            case 0xE0: return "α";
            case 0xE1: return "ä";
            case 0xE2: return "ß";
            case 0xE4: return "µ";
            case 0xEF: return "ö";
            case 0xF4: return "Ω";
            case 0xF5: return "ü";
            case 0xFD: return "÷";
            case 0xFF: return "█";
            default: break;
        }
        // A character that the program drew itself, or one of the Japanese ones
        return c < 0x10 ? "▒" : c < 0x20 || c > 0x7F ? "?" : std::string(1, static_cast<char>(c));
    }

    int columns_;
    int rows_;
    std::array<std::uint8_t, 2 * kLine> memory_{};
    int address_ = 0;
    int shift_ = 0;
    int moves_ = 1;
    bool shifts_ = false;
    bool isOn_ = false;
    bool intoFont_ = false;
    bool isWide_ = true;
    bool hasTwoLines_ = false;
    bool hasHalf_ = false;
    std::uint8_t half_ = 0;
};

/// A text display behind a PCF8574, which turns bytes from the I2C bus into the signals of its pins.
class TextOnI2c {
public:
    void Reset() { last_ = 0; }
    void Write(TextMemory& memory, std::uint8_t pins) {
        // Bit 0 is RS, 1 is R/W, 2 is E, 3 the light and 4 to 7 are D4 to D7.
        if ((last_ & 0x04) && !(pins & 0x04) && !(last_ & 0x02)) {
            memory.Strobe(last_ & 0x01, last_ & 0xF0);
        }
        last_ = pins;
    }

private:
    std::uint8_t last_ = 0;
};

/// A display with single dots and an SSD1306 or SH1106.
class PixelMemory {
public:
    PixelMemory(int rows, bool isSh1106) : rows_(rows), isSh1106_(isSh1106), memory_(kColumns * kPages) { Reset(); }

    void Reset() {
        std::ranges::fill(memory_, std::uint8_t{0});
        command_ = 0;
        waiting_ = 0;
        mode_ = 2;
        column_ = page_ = pageStart_ = columnStart_ = 0;
        pageEnd_ = 7;
        columnEnd_ = 127;
        startLine_ = offset_ = 0;
        isOn_ = isAllOn_ = isInverted_ = isMirrored_ = isUpsideDown_ = false;
    }

    /// The start of a transfer. Its first byte says what follows.
    void Start() { wantsControl_ = true; }

    void Write(std::uint8_t byte) {
        if (wantsControl_) {
            isData_ = byte & 0x40;
            isSingle_ = byte & 0x80; // Only one byte, then the next control byte
            wantsControl_ = false;
            return;
        }
        isData_ ? Data(byte) : Command(byte);
        wantsControl_ = isSingle_;
    }

    /// "1" for a lit dot and "0" for a dark one, line by line.
    [[nodiscard]] std::string Content() const {
        std::string out(static_cast<std::size_t>(kWidth * rows_), '0');
        if (!isOn_) {
            return out;
        }
        for (int y = 0; y < rows_; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                // The glass is mounted so that both have to be mirrored for an upright picture.
                const int line = ((isUpsideDown_ ? y : rows_ - 1 - y) + startLine_ + offset_) % 64;
                const int column = (isMirrored_ ? x : kWidth - 1 - x) + (isSh1106_ ? 2 : 0);
                const bool isSet = memory_[static_cast<std::size_t>(line / 8 * kColumns + column)] >> (line % 8) & 1;
                if (isAllOn_ || isSet != isInverted_) {
                    out[static_cast<std::size_t>(y * kWidth + x)] = '1';
                }
            }
        }
        return out;
    }

private:
    static constexpr int kWidth = 128;
    static constexpr int kColumns = 132; // In the memory of an SH1106. An SSD1306 uses 128 of them.
    static constexpr int kPages = 8;

    void Data(std::uint8_t byte) {
        if (column_ < kColumns) {
            memory_[static_cast<std::size_t>(page_ * kColumns + column_)] = byte;
        }
        if (isSh1106_) {
            column_ = std::min(column_ + 1, kColumns);
        } else if (mode_ == 0) { // Along a line, then to the next one
            if (++column_ > columnEnd_) {
                column_ = columnStart_;
                page_ = page_ >= pageEnd_ ? pageStart_ : page_ + 1;
            }
        } else if (mode_ == 1) { // Down, then to the next column
            if (++page_ > pageEnd_) {
                page_ = pageStart_;
                column_ = column_ >= columnEnd_ ? columnStart_ : column_ + 1;
            }
        } else {
            column_ = (column_ + 1) % kWidth;
        }
        page_ %= kPages;
    }

    /// How many more bytes belong to a command.
    [[nodiscard]] int Parameters(std::uint8_t c) const {
        switch (c) {
            case 0x81: case 0xA8: case 0xD3: case 0xD5: case 0xD9: case 0xDA: case 0xDB: case 0x8D: case 0xAD: return 1;
            case 0x20: return isSh1106_ ? 0 : 1;
            case 0x21: case 0x22: return isSh1106_ ? 0 : 2;
            case 0xA3: return 2;
            case 0x26: case 0x27: return isSh1106_ ? 0 : 6;
            case 0x29: case 0x2A: return isSh1106_ ? 0 : 5;
            default: return 0;
        }
    }

    void Command(std::uint8_t c) {
        if (waiting_ > 0) {
            Parameter(c, --waiting_);
            return;
        }
        command_ = c;
        waiting_ = Parameters(c);
        if (waiting_ > 0) {
            return;
        }
        if (c < 0x10) {
            column_ = (column_ & 0x70) | c;
        } else if (c < 0x20) {
            column_ = (column_ & 0x0F) | (c & 0x0F) << 4;
        } else if (c >= 0x40 && c < 0x80) {
            startLine_ = c & 0x3F;
        } else if (c >= 0xB0 && c < 0xB8) {
            page_ = c & 0x07;
        } else if (c == 0xA0 || c == 0xA1) {
            isMirrored_ = c & 1;
        } else if (c == 0xC0 || c == 0xC8) {
            isUpsideDown_ = c == 0xC8;
        } else if (c == 0xA4 || c == 0xA5) {
            isAllOn_ = c & 1;
        } else if (c == 0xA6 || c == 0xA7) {
            isInverted_ = c & 1;
        } else if (c == 0xAE || c == 0xAF) {
            isOn_ = c & 1;
        }
    }

    void Parameter(std::uint8_t c, int left) {
        if (command_ == 0x20) {
            mode_ = c & 3;
        } else if (command_ == 0xD3) {
            offset_ = c & 0x3F;
        } else if (command_ == 0x21) {
            (left ? columnStart_ : columnEnd_) = c & 0x7F;
            column_ = columnStart_;
        } else if (command_ == 0x22) {
            (left ? pageStart_ : pageEnd_) = c & 0x07;
            page_ = pageStart_;
        }
    }

    int rows_;
    bool isSh1106_;
    std::vector<std::uint8_t> memory_;
    std::uint8_t command_ = 0;
    int waiting_ = 0;
    int mode_ = 2;
    int column_ = 0;
    int page_ = 0;
    int columnStart_ = 0;
    int columnEnd_ = 127;
    int pageStart_ = 0;
    int pageEnd_ = 7;
    int startLine_ = 0;
    int offset_ = 0;
    bool isOn_ = false;
    bool isAllOn_ = false;
    bool isInverted_ = false;
    bool isMirrored_ = false;
    bool isUpsideDown_ = false;
    bool wantsControl_ = true;
    bool isData_ = false;
    bool isSingle_ = false;
};
