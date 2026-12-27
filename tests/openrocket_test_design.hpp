#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace spark3d::test {

/// A small rocket as OpenRocket writes it, made for these tests.
inline constexpr std::string_view kOpenRocketDesign = R"(<?xml version='1.0' encoding='utf-8'?>
<openrocket version="1.10" creator="Test">
  <rocket>
    <name>Tester &amp; Co &#176;1</name>
    <motorconfiguration configid="first"/>
    <motorconfiguration configid="second" default="true"/>
    <subcomponents>
      <stage>
        <name>Sustainer</name>
        <subcomponents>
          <nosecone>
            <name>Tip</name>
            <finish>normal</finish>
            <material type="bulk" density="1000.0">Plastic</material>
            <length>0.08</length>
            <thickness>0.0015</thickness>
            <shape>ogive</shape>
            <shapeparameter>1.0</shapeparameter>
            <aftradius>auto 0.099</aftradius>
            <aftshoulderradius>0.012</aftshoulderradius>
            <aftshoulderlength>0.02</aftshoulderlength>
            <aftshoulderthickness>0.0015</aftshoulderthickness>
            <aftshouldercapped>false</aftshouldercapped>
          </nosecone>
          <bodytube>
            <name>Main tube</name>
            <material type="bulk" density="700.0">Cardboard</material>
            <length>0.3</length>
            <thickness>0.0005</thickness>
            <radius>0.0125</radius>
            <subcomponents>
              <trapezoidfinset>
                <name>Fins</name>
                <fincount>4</fincount>
                <angleoffset method="relative">45.0</angleoffset>
                <axialoffset method="bottom">-0.01</axialoffset>
                <material type="bulk" density="170.0">Balsa</material>
                <thickness>0.002</thickness>
                <crosssection>rounded</crosssection>
                <cant>0.0</cant>
                <filletradius>0.0</filletradius>
                <rootchord>0.05</rootchord>
                <tipchord>0.03</tipchord>
                <sweeplength>0.025</sweeplength>
                <height>0.035</height>
              </trapezoidfinset>
              <launchlug>
                <name>Lug</name>
                <instancecount>2</instancecount>
                <instanceseparation>0.1</instanceseparation>
                <axialoffset method="top">0.05</axialoffset>
                <material type="bulk" density="700.0">Cardboard</material>
                <radius>0.0022</radius>
                <length>0.03</length>
                <thickness>0.0003</thickness>
              </launchlug>
              <innertube>
                <name>Motor tube</name>
                <axialoffset method="bottom">0.005</axialoffset>
                <material type="bulk" density="700.0">Cardboard</material>
                <length>0.07</length>
                <outerradius>0.0095</outerradius>
                <thickness>0.0004</thickness>
                <clusterconfiguration>single</clusterconfiguration>
                <motormount>
                  <overhang>0.003</overhang>
                  <motor configid="first">
                    <manufacturer>Another</manufacturer>
                    <designation>X1</designation>
                    <diameter>0.018</diameter>
                    <delay>3.0</delay>
                  </motor>
                  <motor configid="second">
                    <manufacturer>Test Works</manufacturer>
                    <designation>T10</designation>
                    <diameter>0.018</diameter>
                    <delay>5.0</delay>
                  </motor>
                </motormount>
              </innertube>
              <centeringring>
                <name>Ring</name>
                <instancecount>2</instancecount>
                <instanceseparation>0.05</instanceseparation>
                <axialoffset method="bottom">-0.012</axialoffset>
                <material type="bulk" density="600.0">Plywood</material>
                <length>0.002</length>
                <outerradius>auto</outerradius>
                <innerradius>auto</innerradius>
              </centeringring>
              <parachute>
                <name>Chute</name>
                <axialoffset method="top">0.03</axialoffset>
                <overridemass>0.006</overridemass>
                <overridesubcomponentsmass>false</overridesubcomponentsmass>
                <packedlength>0.04</packedlength>
                <cd>auto 0.8</cd>
                <material type="surface" density="0.04">Plastic</material>
                <deployevent>ejection</deployevent>
                <diameter>0.3</diameter>
                <linecount>6</linecount>
                <linelength>0.3</linelength>
                <linematerial type="line" density="0.001">Thread</linematerial>
              </parachute>
              <masscomponent>
                <name>Altimeter</name>
                <axialoffset method="middle">0.0</axialoffset>
                <packedlength>0.03</packedlength>
                <mass>0.009</mass>
              </masscomponent>
            </subcomponents>
          </bodytube>
        </subcomponents>
      </stage>
    </subcomponents>
  </rocket>
  <simulations>
    <simulation status="uptodate">
      <name>Calm</name>
      <conditions>
        <configid>first</configid>
        <launchrodlength>2.0</launchrodlength>
      </conditions>
    </simulation>
    <simulation status="uptodate">
      <name>Windy</name>
      <conditions>
        <configid>second</configid>
        <launchrodlength>1.2</launchrodlength>
        <launchintowind>false</launchintowind>
        <launchrodangle>5.0</launchrodangle>
        <launchroddirection>90.0</launchroddirection>
        <windaverage>3.0</windaverage>
        <winddirection>3.141592653589793</winddirection>
        <launchaltitude>250.0</launchaltitude>
      </conditions>
      <flightdata maxaltitude="100.0">
        <databranch name="Sustainer"><datapoint>0,1,2</datapoint></databranch>
      </flightdata>
    </simulation>
  </simulations>
</openrocket>
)";

/// The motor that the design names.
inline constexpr std::string_view kOpenRocketTestMotor =
    "; made for this test\nT10 18 70 3-5-7 0.012 0.024 TestWorks\n 0.1 14\n 0.5 6\n 1.8 5\n 1.9 0\n";

inline std::string With(std::string text, std::string_view from, std::string_view to) {
    const auto at = text.find(from);
    return at == std::string::npos ? std::string() : text.replace(at, from.size(), to);
}

/// A zip file with one packed file in it.
inline std::string ZipOf(std::string_view name, std::string_view packed, std::uint32_t method, std::size_t size) {
    const auto little = [](std::size_t value, int bytes) {
        std::string out;
        for (int i = 0; i < bytes; ++i) {
            out += i < 4 ? static_cast<char>(static_cast<unsigned char>((value >> (8 * i)) & 0xFFU)) : '\0';
        }
        return out;
    };
    const std::string common = little(20, 2) + little(0, 2) + little(method, 2) + little(0, 8) + little(packed.size(), 4) +
                               little(size, 4) + little(name.size(), 2) + little(0, 2);
    const std::string local = "PK\x03\x04" + common + std::string(name) + std::string(packed);
    const std::string entry = "PK\x01\x02" + little(20, 2) + common + little(0, 10) + little(0, 4) + std::string(name);
    return local + entry + "PK\x05\x06" + little(0, 4) + little(1, 2) + little(1, 2) + little(entry.size(), 4) +
           little(local.size(), 4) + little(0, 2);
}

} // namespace spark3d::test
