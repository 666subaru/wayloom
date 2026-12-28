#pragma once

#include <QColor>
#include <QIcon>

namespace wayloom {

class UiIcons {
public:
    enum class Name {
        FolderPlus,
        FolderOpen,
        Refresh,
        Settings,
        Sliders,
        Play,
        Pause,
        Stop,
        SkipNext,
        StarOutline,
        StarFilled,
        Plus,
        Tune,
        Save,
        Upload,
        Trash,
        Copy,
        Reset,
        AutoTune,
        Search,
        ExternalLink,
        Download,
        SortAsc,
        SortDesc,
        Monitor,
        VolumeOn,
        VolumeOff,
        WindowPlay,
        Tag,
        Grid,
        Keyboard
    };

    static QIcon icon(Name name, const QColor &color = QColor(0xd5, 0xdb, 0xe5), int size = 16);
};

} // namespace wayloom
