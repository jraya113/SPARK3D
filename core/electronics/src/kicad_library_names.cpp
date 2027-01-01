#include "kicad_library_names.hpp"

#include <algorithm>
#include <array>

namespace spark3d::electronics {

namespace {

// The libraries of KiCad 10.0.9, sorted. Another version of KiCad in tools-manifest.json needs a new list: these are the
// names in its folders share/kicad/symbols and share/kicad/footprints.
// clang-format off
constexpr std::array<std::string_view, 223> kSymbols{{
    "4xxx", "4xxx_IEEE", "74xGxx", "74xx", "74xx_IEEE", "Amplifier_Audio", "Amplifier_Buffer", "Amplifier_Current", "Amplifier_Difference",
    "Amplifier_Instrumentation", "Amplifier_Operational", "Amplifier_Video", "Analog", "Analog_ADC", "Analog_DAC", "Analog_Switch", "Audio",
    "Auxiliary_Items", "Battery_Management", "Buffer", "CPLD_Altera", "CPLD_Microchip", "CPLD_Renesas", "CPLD_Xilinx", "CPU",
    "CPU_NXP_6800", "CPU_NXP_68000", "CPU_NXP_IMX", "CPU_PowerPC", "Comparator", "Connector", "Connector_Audio", "Connector_Generic",
    "Connector_Generic_MountingPin", "Connector_Generic_Shielded", "Converter_ACDC", "Converter_DCDC", "Converter_DCDC_Isolated",
    "DSP_AnalogDevices", "DSP_Freescale", "DSP_Microchip_DSPIC33", "DSP_Motorola", "DSP_Texas", "Device", "Diode", "Diode_Bridge",
    "Diode_Laser", "Display_Character", "Display_Graphic", "Driver", "Driver_Display", "Driver_FET", "Driver_LED", "Driver_Motor",
    "FPGA_Altera_MAX10", "FPGA_CologneChip_GateMate", "FPGA_Efinix_Trion", "FPGA_Lattice", "FPGA_Microsemi", "FPGA_Xilinx",
    "FPGA_Xilinx_Artix7", "FPGA_Xilinx_Kintex7", "FPGA_Xilinx_Spartan6", "FPGA_Xilinx_Virtex5", "FPGA_Xilinx_Virtex6",
    "FPGA_Xilinx_Virtex7", "Fiber_Optic", "Filter", "GPU", "Graphic", "Interface", "Interface_CAN_LIN", "Interface_CurrentLoop",
    "Interface_Ethernet", "Interface_Expansion", "Interface_HDMI", "Interface_HID", "Interface_LineDriver", "Interface_Optical",
    "Interface_Telecom", "Interface_UART", "Interface_USB", "Isolator", "Isolator_Analog", "Jumper", "LED", "Logic_LevelTranslator",
    "Logic_Programmable", "MCU_AnalogDevices", "MCU_Cypress", "MCU_Dialog", "MCU_Espressif", "MCU_Intel", "MCU_Microchip_8051",
    "MCU_Microchip_ATmega", "MCU_Microchip_ATtiny", "MCU_Microchip_AVR", "MCU_Microchip_AVR_Dx", "MCU_Microchip_PIC10",
    "MCU_Microchip_PIC12", "MCU_Microchip_PIC16", "MCU_Microchip_PIC18", "MCU_Microchip_PIC24", "MCU_Microchip_PIC32", "MCU_Microchip_SAMA",
    "MCU_Microchip_SAMD", "MCU_Microchip_SAME", "MCU_Microchip_SAML", "MCU_Microchip_SAMV", "MCU_Module", "MCU_NXP_ColdFire",
    "MCU_NXP_HC11", "MCU_NXP_HC12", "MCU_NXP_HCS12", "MCU_NXP_Kinetis", "MCU_NXP_LPC", "MCU_NXP_MAC7100", "MCU_NXP_MCore", "MCU_NXP_NTAG",
    "MCU_NXP_S08", "MCU_Nordic", "MCU_Parallax", "MCU_Puya", "MCU_RaspberryPi", "MCU_Renesas_Synergy_S1", "MCU_STC", "MCU_ST_STM32C0",
    "MCU_ST_STM32F0", "MCU_ST_STM32F1", "MCU_ST_STM32F2", "MCU_ST_STM32F3", "MCU_ST_STM32F4", "MCU_ST_STM32F7", "MCU_ST_STM32G0",
    "MCU_ST_STM32G4", "MCU_ST_STM32H5", "MCU_ST_STM32H7", "MCU_ST_STM32L0", "MCU_ST_STM32L1", "MCU_ST_STM32L4", "MCU_ST_STM32L5",
    "MCU_ST_STM32MP1", "MCU_ST_STM32U0", "MCU_ST_STM32U5", "MCU_ST_STM32WB", "MCU_ST_STM32WL", "MCU_ST_STM8", "MCU_SiFive",
    "MCU_SiliconLabs", "MCU_Texas", "MCU_Texas_MSP430", "MCU_Texas_SimpleLink", "MCU_Trident", "MCU_WCH_RiscV", "Mechanical",
    "Memory_EEPROM", "Memory_EPROM", "Memory_Flash", "Memory_NVRAM", "Memory_RAM", "Memory_ROM", "Memory_UniqueID", "Motor", "Oscillator",
    "Potentiometer_Digital", "Power_Management", "Power_Protection", "Power_Supervisor", "RF", "RF_AM_FM", "RF_Amplifier", "RF_Bluetooth",
    "RF_Filter", "RF_GPS", "RF_GSM", "RF_Mixer", "RF_Module", "RF_NFC", "RF_RFID", "RF_Switch", "RF_WiFi", "RF_ZigBee", "Reference_Current",
    "Reference_Voltage", "Regulator_Controller", "Regulator_Current", "Regulator_Linear", "Regulator_SwitchedCapacitor",
    "Regulator_Switching", "Relay", "Relay_SolidState", "Security", "Sensor", "Sensor_Audio", "Sensor_Current", "Sensor_Distance",
    "Sensor_Energy", "Sensor_Gas", "Sensor_Humidity", "Sensor_Magnetic", "Sensor_Motion", "Sensor_Optical", "Sensor_Pressure",
    "Sensor_Proximity", "Sensor_Temperature", "Sensor_Touch", "Sensor_Voltage", "Simulation_SPICE", "Switch", "Timer", "Timer_PLL",
    "Timer_RTC", "Transformer", "Transistor_Array", "Transistor_BJT", "Transistor_FET", "Transistor_FET_Other", "Transistor_IGBT",
    "Transistor_Power_Module", "Triac_Thyristor", "Valve", "Video", "power",
}};

constexpr std::array<std::string_view, 155> kFootprints{{
    "Audio_Module", "Battery", "Button_Switch_Keyboard", "Button_Switch_SMD", "Button_Switch_THT", "Buzzer_Beeper", "Calibration_Scale",
    "Capacitor_SMD", "Capacitor_THT", "Capacitor_Tantalum_SMD", "Connector", "Connector_AMASS", "Connector_Amphenol", "Connector_Audio",
    "Connector_BarrelJack", "Connector_Card", "Connector_Coaxial", "Connector_DIN", "Connector_Dsub", "Connector_FFC-FPC",
    "Connector_Harting", "Connector_Harwin", "Connector_Hirose", "Connector_Hirose_DF40", "Connector_Hirose_FX8", "Connector_IDC",
    "Connector_JAE", "Connector_JAE_WP7B", "Connector_JST", "Connector_Molex", "Connector_Molex_Milligrid", "Connector_PCBEdge",
    "Connector_Phoenix_GMSTB", "Connector_Phoenix_MC", "Connector_Phoenix_MC_HighVoltage", "Connector_Phoenix_MSTB",
    "Connector_Phoenix_SPT", "Connector_Pin", "Connector_PinHeader_1.00mm", "Connector_PinHeader_1.27mm", "Connector_PinHeader_2.00mm",
    "Connector_PinHeader_2.54mm", "Connector_PinSocket_1.00mm", "Connector_PinSocket_1.27mm", "Connector_PinSocket_2.00mm",
    "Connector_PinSocket_2.54mm", "Connector_RJ", "Connector_SATA_SAS", "Connector_Samtec", "Connector_Samtec_EdgeRate",
    "Connector_Samtec_FSI", "Connector_Samtec_HLE_SMD", "Connector_Samtec_HLE_THT", "Connector_Samtec_HPM_THT", "Connector_Samtec_HSEC8",
    "Connector_Samtec_LTMM", "Connector_Samtec_MicroMate", "Connector_Samtec_MicroPower", "Connector_Stocko", "Connector_TE-Connectivity",
    "Connector_USB", "Connector_Video", "Connector_Wago", "Connector_Wire", "Connector_Wuerth", "Connector_Zhaoxing", "Converter_ACDC",
    "Converter_DCDC", "Crystal", "Diode_SMD", "Diode_THT", "Display", "Display_7Segment", "Ferrite_THT", "Fiducial", "Filter", "Fuse",
    "Heatsink", "Inductor_SMD", "Inductor_SMD_Wurth", "Inductor_THT", "Inductor_THT_Wurth", "Jumper", "LED_SMD", "LED_THT", "Module",
    "Motors", "MountingEquipment", "MountingHole", "Mounting_Wuerth", "NetTie", "OptoDevice", "Oscillator", "Package_BGA", "Package_CSP",
    "Package_DFN_QFN", "Package_DIP", "Package_DirectFET", "Package_LCC", "Package_LGA", "Package_QFP", "Package_SIP", "Package_SO",
    "Package_SON", "Package_SO_J-Lead", "Package_TO_SOT_SMD", "Package_TO_SOT_THT", "Panelization", "Potentiometer_SMD",
    "Potentiometer_THT", "RF", "RF_Antenna", "RF_Converter", "RF_GPS", "RF_GSM", "RF_Mini-Circuits", "RF_Module", "RF_Shielding", "RF_WiFi",
    "Relay_SMD", "Relay_THT", "Resistor_SMD", "Resistor_THT", "Rotary_Encoder", "Sensor", "Sensor_Audio", "Sensor_Current",
    "Sensor_Distance", "Sensor_Humidity", "Sensor_Motion", "Sensor_Pressure", "Sensor_Voltage", "Socket", "Symbol", "TerminalBlock",
    "TerminalBlock_4Ucon", "TerminalBlock_Altech", "TerminalBlock_CUI", "TerminalBlock_Degson", "TerminalBlock_Dinkle",
    "TerminalBlock_MetzConnect", "TerminalBlock_Ningbo-Kagnex", "TerminalBlock_Philmore", "TerminalBlock_Phoenix", "TerminalBlock_RND",
    "TerminalBlock_TE-Connectivity", "TerminalBlock_WAGO", "TerminalBlock_Wuerth", "TestPoint", "Transformer_SMD", "Transformer_THT",
    "Transistor_Power", "Transistor_Power_Module", "Valve", "Varistor",
}};
// clang-format on

} // namespace

bool IsNameOfKicad(KicadLibraryKind kind, std::string_view name) {
    return kind == KicadLibraryKind::Symbols ? std::binary_search(kSymbols.begin(), kSymbols.end(), name)
                                             : std::binary_search(kFootprints.begin(), kFootprints.end(), name);
}

} // namespace spark3d::electronics
