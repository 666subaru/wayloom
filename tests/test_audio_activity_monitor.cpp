#include "core/AudioActivityMonitor.h"
#include "core/ConfigManager.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>

using wayloom::AudioActivityMonitor;

namespace {
int g_failures = 0;

void check(bool cond, const char *name) {
    if (!cond) {
        std::cerr << "[FAIL] " << name << std::endl;
        ++g_failures;
    } else {
        std::cout << "[PASS] " << name << std::endl;
    }
}
} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);

    const qint64 selfPid = 5000;
    const QSet<qint64> excluded = {266172};
    auto isDesc = [](qint64 pid) { return pid == 5001; };

    // 1. Own streams only (mpv in-process, excluded Proton wallpaper64.exe, WebEngine child, Wallpaper Engine name)
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"alsa_output.speaker"}}]},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":1,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":5000,"application.name":"mpv"},"params":{"Props":[{"mute":false,"channelVolumes":[0.8,0.8]}]}}},
            {"id":2,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":266172,"application.name":"wine64-preloader"},"params":{"Props":[{"mute":false,"channelVolumes":[0.5,0.5]}]}}},
            {"id":3,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":5001,"application.name":"QtWebEngineProcess"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":4,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":99999,"application.name":"Wallpaper Engine"},"params":{"Props":[{"mute":false,"channelVolumes":[0.5,0.5]}]}}},
            {"id":10,"type":"PipeWire:Interface:Link","info":{"output-node-id":1,"input-node-id":51}},
            {"id":11,"type":"PipeWire:Interface:Link","info":{"output-node-id":2,"input-node-id":51}},
            {"id":12,"type":"PipeWire:Interface:Link","info":{"output-node-id":3,"input-node-id":51}},
            {"id":13,"type":"PipeWire:Interface:Link","info":{"output-node-id":4,"input-node-id":51}}
        ])json";
        check(!AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: own audio streams never trigger self-mute");
    }

    // 2. Non-audible streams (idle, muted, softMute, 0% volume, Notification, mic input)
    {
        const QByteArray json = R"json([
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":10,"type":"PipeWire:Interface:Node","info":{"state":"idle","props":{"media.class":"Stream/Output/Audio","application.process.id":20000,"application.name":"Spotify"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":11,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":20001,"application.name":"Spotify"},"params":{"Props":[{"mute":true,"channelVolumes":[1.0,1.0]}]}}},
            {"id":12,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":20002,"application.name":"Spotify"},"params":{"Props":[{"softMute":true,"channelVolumes":[1.0,1.0]}]}}},
            {"id":13,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":20003,"application.name":"Spotify"},"params":{"Props":[{"mute":false,"channelVolumes":[0.0,0.0]}]}}},
            {"id":14,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","media.role":"Notification","application.process.id":20004,"application.name":"Plasma"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":15,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Input/Audio","application.process.id":20005,"application.name":"Discord"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":20,"type":"PipeWire:Interface:Link","info":{"output-node-id":10,"input-node-id":51}},
            {"id":21,"type":"PipeWire:Interface:Link","info":{"output-node-id":11,"input-node-id":51}},
            {"id":22,"type":"PipeWire:Interface:Link","info":{"output-node-id":12,"input-node-id":51}},
            {"id":23,"type":"PipeWire:Interface:Link","info":{"output-node-id":13,"input-node-id":51}},
            {"id":24,"type":"PipeWire:Interface:Link","info":{"output-node-id":14,"input-node-id":51}}
        ])json";
        check(!AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: idle, muted, zero-vol, notification, and mic streams ignored");
    }

    // 3. Virtual microphone null-sink (URDP pacat -> urdp_tablet_mic_in) while default sink is urdp_tablet
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"urdp_tablet"}}]},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"suspended","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":116,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"urdp_tablet_mic_in","factory.name":"support.null-audio-sink","object.serial":402}}},
            {"id":149,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"urdp_tablet","factory.name":"support.null-audio-sink","object.serial":602}}},
            {"id":126,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":11139,"application.name":"pacat","target.object":"urdp_tablet_mic_in"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0]}]}}},
            {"id":103,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":266172,"application.name":"Wallpaper Engine"},"params":{"Props":[{"mute":false,"channelVolumes":[0.5,0.5]}]}}},
            {"id":500,"type":"PipeWire:Interface:Link","info":{"output-node-id":126,"input-node-id":116}},
            {"id":501,"type":"PipeWire:Interface:Link","info":{"output-node-id":103,"input-node-id":149}}
        ])json";
        check(!AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: virtual microphone null-sink (pacat -> urdp_tablet_mic_in) does not mute wallpaper");
    }

    // 4. Same URDP setup + Spotify playing on selected virtual default sink (urdp_tablet)
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"urdp_tablet"}}]},
            {"id":116,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"urdp_tablet_mic_in","factory.name":"support.null-audio-sink"}}},
            {"id":149,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"urdp_tablet","factory.name":"support.null-audio-sink"}}},
            {"id":126,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":11139,"application.name":"pacat","target.object":"urdp_tablet_mic_in"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0]}]}}},
            {"id":103,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":266172,"application.name":"Wallpaper Engine"},"params":{"Props":[{"mute":false,"channelVolumes":[0.5,0.5]}]}}},
            {"id":150,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":20504,"application.name":"Spotify"},"params":{"Props":[{"mute":false,"channelVolumes":[0.8,0.8]}]}}},
            {"id":500,"type":"PipeWire:Interface:Link","info":{"output-node-id":126,"input-node-id":116}},
            {"id":501,"type":"PipeWire:Interface:Link","info":{"output-node-id":103,"input-node-id":149}},
            {"id":502,"type":"PipeWire:Interface:Link","info":{"output-node-id":150,"input-node-id":149}}
        ])json";
        check(AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: Spotify on selected virtual default sink (urdp_tablet) mutes wallpaper");
    }

    // 5. Wallpaper on Laptop Speakers (default), music routed to another REAL hardware output (HDMI / Bluetooth)
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"alsa_output.pci.HiFi__Speaker__sink"}}]},
            {"id":50,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.pci.HiFi__HDMI1__sink","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.pci.HiFi__Speaker__sink","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":116,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"urdp_tablet_mic_in","factory.name":"support.null-audio-sink"}}},
            {"id":103,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":266172,"application.name":"Wallpaper Engine"},"params":{"Props":[{"mute":false,"channelVolumes":[0.5,0.5]}]}}},
            {"id":126,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":11139,"application.name":"pacat","target.object":"urdp_tablet_mic_in"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0]}]}}},
            {"id":155,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":31000,"application.name":"Google Chrome"},"params":{"Props":[{"mute":false,"channelVolumes":[0.9,0.9]}]}}},
            {"id":500,"type":"PipeWire:Interface:Link","info":{"output-node-id":126,"input-node-id":116}},
            {"id":501,"type":"PipeWire:Interface:Link","info":{"output-node-id":103,"input-node-id":51}},
            {"id":502,"type":"PipeWire:Interface:Link","info":{"output-node-id":155,"input-node-id":50}}
        ])json";
        check(AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: music on secondary real hardware sink (HDMI) mutes wallpaper on Speakers");
    }

    // 6. EasyEffects running while default sink remains Laptop Speakers and NO music is playing -> must NOT mute
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"alsa_output.speaker"}}]},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":200,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"easyeffects_sink","node.virtual":true,"application.process.id":8888}}},
            {"id":201,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":8888,"application.name":"EasyEffects","node.name":"ee_soe_output_level"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":103,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":266172,"application.name":"Wallpaper Engine"},"params":{"Props":[{"mute":false,"channelVolumes":[0.5,0.5]}]}}},
            {"id":600,"type":"PipeWire:Interface:Link","info":{"output-node-id":201,"input-node-id":51}},
            {"id":601,"type":"PipeWire:Interface:Link","info":{"output-node-id":103,"input-node-id":51}}
        ])json";
        check(!AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: idle EasyEffects with default sink = Speaker does not self-mute wallpaper");
    }

    // 7. EasyEffects open with default sink = Speaker, AND Spotify explicitly routed into easyeffects_sink -> MUST mute
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"alsa_output.speaker"}}]},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":200,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"easyeffects_sink","node.virtual":true,"application.process.id":8888}}},
            {"id":201,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":8888,"application.name":"EasyEffects","node.name":"ee_soe_output_level"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":202,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":44000,"application.name":"Spotify"},"params":{"Props":[{"mute":false,"channelVolumes":[0.8,0.8]}]}}},
            {"id":600,"type":"PipeWire:Interface:Link","info":{"output-node-id":201,"input-node-id":51}},
            {"id":601,"type":"PipeWire:Interface:Link","info":{"output-node-id":202,"input-node-id":200}}
        ])json";
        check(AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: Spotify routed through easyeffects_sink -> Speaker mutes wallpaper");
    }

    // 8. EasyEffects as default sink with NO music playing -> must NOT mute
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"easyeffects_sink"}}]},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":200,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"easyeffects_sink","node.virtual":true}}},
            {"id":201,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":8888,"application.name":"EasyEffects"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":600,"type":"PipeWire:Interface:Link","info":{"output-node-id":201,"input-node-id":51}}
        ])json";
        check(!AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: idle EasyEffects as default sink does not mute wallpaper");
    }

    // 9. Generic PipeWire filter-chain / loopback (node.link-group) idle on Speaker -> must NOT mute
    {
        const QByteArray json = R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"alsa_output.speaker"}}]},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":301,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.process.id":7777,"application.name":"pipewire","node.name":"effect_output.eq","node.link-group":"pipewire-eq-1"},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":700,"type":"PipeWire:Interface:Link","info":{"output-node-id":301,"input-node-id":51}}
        ])json";
        check(!AudioActivityMonitor::detectExternalAudioFromPwDump(json, selfPid, excluded, isDesc),
              "pw: idle PipeWire filter-chain (node.link-group) on Speaker does not mute wallpaper");
    }

    // 10. pactl fallback: virtual mic null-sink ignored, idle EasyEffects ignored, HDMI hardware sink triggers mute
    {
        const QString sinksAndIdle = QStringLiteral(
            "Sink #50\n"
            "\tName: alsa_output.pci.HiFi__HDMI1__sink\n"
            "\tDriver: PipeWire\n"
            "\tProperties:\n"
            "\t\tfactory.name = \"api.alsa.pcm.sink\"\n"
            "\t\tdevice.api = \"alsa\"\n"
            "Sink #51\n"
            "\tName: alsa_output.pci.HiFi__Speaker__sink\n"
            "\tDriver: PipeWire\n"
            "\tProperties:\n"
            "\t\tfactory.name = \"api.alsa.pcm.sink\"\n"
            "\t\tdevice.api = \"alsa\"\n"
            "Sink #402\n"
            "\tName: urdp_tablet_mic_in\n"
            "\tDriver: PipeWire\n"
            "\tProperties:\n"
            "\t\tfactory.name = \"support.null-audio-sink\"\n"
            "Sink #602\n"
            "\tName: urdp_tablet\n"
            "\tDriver: PipeWire\n"
            "\tProperties:\n"
            "\t\tfactory.name = \"support.null-audio-sink\"\n"
            "Sink Input #414\n"
            "\tSink: 402\n"
            "\tCorked: no\n"
            "\tMute: no\n"
            "\tVolume: mono: 65536 / 100%\n"
            "\t\tapplication.name = \"pacat\"\n"
            "\t\tapplication.process.id = \"11139\"\n"
            "Sink Input #415\n"
            "\tSink: 51\n"
            "\tCorked: no\n"
            "\tMute: no\n"
            "\tVolume: front-left: 65536 / 100%\n"
            "\t\tapplication.name = \"EasyEffects\"\n"
            "\t\tapplication.process.id = \"8888\"\n"
            "Sink Input #44780\n"
            "\tSink: 51\n"
            "\tCorked: no\n"
            "\tMute: no\n"
            "\tVolume: front-left: 33423 / 51%\n"
            "\t\tapplication.name = \"Wallpaper Engine\"\n"
            "\t\tapplication.process.id = \"266172\"\n");

        check(!AudioActivityMonitor::detectExternalAudioFromPactl(
                  sinksAndIdle, selfPid, excluded, isDesc, QStringLiteral("alsa_output.pci.HiFi__Speaker__sink")),
              "pactl: virtual mic null-sink and idle EasyEffects do not mute wallpaper");

        const QString withHdmiMusic = sinksAndIdle + QStringLiteral(
            "Sink Input #900\n"
            "\tSink: 50\n"
            "\tCorked: no\n"
            "\tMute: no\n"
            "\tVolume: front-left: 65536 / 100%\n"
            "\t\tapplication.name = \"Google Chrome\"\n"
            "\t\tapplication.process.id = \"31000\"\n");

        check(AudioActivityMonitor::detectExternalAudioFromPactl(
                  withHdmiMusic, selfPid, excluded, isDesc, QStringLiteral("alsa_output.pci.HiFi__Speaker__sink")),
              "pactl: music on secondary real hardware sink (HDMI) mutes wallpaper on Speakers");
    }

    // 11. Native video wallpaper: in-process libmpv streams have no PID of their own, only their client does
    {
        const auto dump = [](int clientPid) {
            return QByteArray(R"json([
            {"id":0,"type":"PipeWire:Interface:Metadata","metadata":[{"subject":0,"key":"default.audio.sink","value":{"name":"alsa_output.speaker"}}]},
            {"id":51,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Audio/Sink","node.name":"alsa_output.speaker","factory.name":"api.alsa.pcm.sink","device.api":"alsa"}}},
            {"id":92,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","application.name":"mpv","node.name":"mpv","client.id":91},"params":{"Props":[{"mute":false,"channelVolumes":[1.0,1.0]}]}}},
            {"id":91,"type":"PipeWire:Interface:Client","info":{"props":{"application.process.id":)json") +
                   QByteArray::number(clientPid) + QByteArray(R"json(}}},
            {"id":500,"type":"PipeWire:Interface:Link","info":{"output-node-id":92,"input-node-id":51}}
        ])json");
        };
        check(!AudioActivityMonitor::detectExternalAudioFromPwDump(dump(5000), selfPid, excluded, isDesc),
              "pw: own in-process mpv stream (PID only on client) does not self-mute");
        check(AudioActivityMonitor::detectExternalAudioFromPwDump(dump(31000), selfPid, excluded, isDesc),
              "pw: a separate mpv player (PID only on client) mutes wallpaper");

        const auto text = [](int clientPid) {
            return QStringLiteral(
                       "Sink #51\n"
                       "\tName: alsa_output.speaker\n"
                       "\t\tdevice.api = \"alsa\"\n"
                       "Sink Input #48453\n"
                       "\tClient: 48450\n"
                       "\tSink: 51\n"
                       "\tCorked: no\n"
                       "\tMute: no\n"
                       "\tVolume: front-left: 65536 / 100%\n"
                       "\t\tapplication.name = \"mpv\"\n"
                       "Client #48450\n"
                       "\t\tapplication.process.id = \"%1\"\n").arg(clientPid);
        };
        check(!AudioActivityMonitor::detectExternalAudioFromPactl(text(5000), selfPid, excluded, isDesc),
              "pactl: own in-process mpv stream (PID only on client) does not self-mute");
        check(AudioActivityMonitor::detectExternalAudioFromPactl(text(31000), selfPid, excluded, isDesc),
              "pactl: a separate mpv player (PID only on client) mutes wallpaper");
    }

    // 12. Level metering: an open stream that only carries digital silence is not playing
    {
        const auto pcm = [](std::initializer_list<float> v) {
            return QByteArray(reinterpret_cast<const char *>(v.begin()), qsizetype(v.size() * sizeof(float)));
        };
        QByteArray silence = pcm({0.0f, 0.0f, -0.0f, 0.0f});
        check(!AudioActivityMonitor::takeAudibleSamples(silence) && silence.isEmpty(), "level: zeros are silence");
        QByteArray quiet = pcm({0.0f, -0.0005f});
        check(AudioActivityMonitor::takeAudibleSamples(quiet) && quiet.isEmpty(), "level: quiet music is audible");
        QByteArray split = pcm({0.0f, 0.5f});
        const QByteArray tail = split.right(2);
        split.chop(2);
        check(!AudioActivityMonitor::takeAudibleSamples(split) && split.size() == 2, "level: partial sample is kept");
        split += tail;
        check(AudioActivityMonitor::takeAudibleSamples(split), "level: split sample is reassembled");

        const QByteArray json = R"json([
            {"id":30,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","object.serial":700,"application.process.id":31000}}},
            {"id":31,"type":"PipeWire:Interface:Node","info":{"state":"running","props":{"media.class":"Stream/Output/Audio","object.serial":701,"application.process.id":5000}}}
        ])json";
        check(AudioActivityMonitor::externalStreamsFromPwDump(json, selfPid, excluded, isDesc) == QVector<qint64>{700},
              "pw: only the external stream is metered");
    }

    // 13. ConfigManager muteOnOtherAudio persistence roundtrip (isolated temp dir)
    {
        QTemporaryDir tmp;
        check(tmp.isValid(), "config: created isolated temp XDG_CONFIG_HOME");
        if (tmp.isValid()) {
            qputenv("XDG_CONFIG_HOME", tmp.path().toUtf8());
            wayloom::AppConfig defCfg = wayloom::ConfigManager::load();
            check(defCfg.muteOnOtherAudio == true, "config: muteOnOtherAudio defaults to true");
            defCfg.muteOnOtherAudio = false;
            check(wayloom::ConfigManager::save(defCfg), "config: save muteOnOtherAudio=false");
            check(wayloom::ConfigManager::load().muteOnOtherAudio == false, "config: reload muteOnOtherAudio=false");
            defCfg.muteOnOtherAudio = true;
            check(wayloom::ConfigManager::save(defCfg), "config: save muteOnOtherAudio=true");
            check(wayloom::ConfigManager::load().muteOnOtherAudio == true, "config: reload muteOnOtherAudio=true");
        }
    }

    if (g_failures > 0) {
        std::cerr << "FAILED: " << g_failures << " test(s)" << std::endl;
        return 1;
    }
    std::cout << "ALL_TESTS_PASSED" << std::endl;
    return 0;
}
