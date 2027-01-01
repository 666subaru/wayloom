#include "ProtonBridgeBackend.h"
#include "core/HostEnv.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>
#include <QThread>
#include <QWheelEvent>

#include <csignal>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace wayloom {

// --- ProtonGlCanvas ---

ProtonGlCanvas::ProtonGlCanvas(QWidget *parent)
    : QOpenGLWidget(parent) {
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
}

ProtonGlCanvas::~ProtonGlCanvas() {
    cleanupGl();
}

void ProtonGlCanvas::cleanupGl() {
    if (context()) {
        makeCurrent();
        if (m_texId != 0) {
            glDeleteTextures(1, &m_texId);
            m_texId = 0;
        }
        delete m_shader;
        m_shader = nullptr;
        doneCurrent();
    } else {
        m_texId = 0;
        delete m_shader;
        m_shader = nullptr;
    }
    QMutexLocker lock(&m_mutex);
    m_texW = 0;
    m_texH = 0;
    m_frameDirty = m_latestFrame.valid();
}

void ProtonGlCanvas::submitFrame(const CapturedFrame &frame, bool clearOverlay) {
    if (!frame.valid()) {
        return;
    }
    {
        QMutexLocker lock(&m_mutex);
        m_latestFrame = frame;
        m_frameDirty = true;
        if (clearOverlay) {
            m_overlayMsg.clear();
        }
    }
    update();
}

void ProtonGlCanvas::setScaleMode(ScaleMode mode) {
    m_scaleMode = mode;
    update();
}

namespace {
uint32_t qtButtonToLinuxCode(Qt::MouseButton btn) {
    switch (btn) {
    case Qt::LeftButton: return 0x110;   // BTN_LEFT
    case Qt::RightButton: return 0x111;  // BTN_RIGHT
    case Qt::MiddleButton: return 0x112; // BTN_MIDDLE
    case Qt::BackButton: return 0x113;   // BTN_SIDE
    case Qt::ForwardButton: return 0x114;// BTN_EXTRA
    default: return 0;
    }
}
} // namespace

void ProtonGlCanvas::mouseMoveEvent(QMouseEvent *event) {
    if (width() > 0 && height() > 0) {
        double nx = event->position().x() / static_cast<double>(width());
        const double ny = event->position().y() / static_cast<double>(height());
        if (m_flipHorizontal) nx = 1.0 - nx;
        Q_EMIT pointerMoved(nx, ny);
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void ProtonGlCanvas::mousePressEvent(QMouseEvent *event) {
    setFocus(Qt::MouseFocusReason);
    if (width() > 0 && height() > 0) {
        double nx = event->position().x() / static_cast<double>(width());
        const double ny = event->position().y() / static_cast<double>(height());
        if (m_flipHorizontal) nx = 1.0 - nx;
        Q_EMIT pointerMoved(nx, ny);
    }
    const uint32_t code = qtButtonToLinuxCode(event->button());
    if (code != 0) {
        Q_EMIT mouseButtonChanged(code, true);
    }
    event->accept();
}

void ProtonGlCanvas::mouseReleaseEvent(QMouseEvent *event) {
    const uint32_t code = qtButtonToLinuxCode(event->button());
    if (code != 0) {
        Q_EMIT mouseButtonChanged(code, false);
    }
    event->accept();
}

void ProtonGlCanvas::wheelEvent(QWheelEvent *event) {
    const QPoint angle = event->angleDelta();
    // Linux/libei discrete scroll: positive Y scrolls down, Qt positive Y scrolls up
    const int dx = angle.x() / 120;
    const int dy = -(angle.y() / 120);
    if (dx != 0 || dy != 0) {
        Q_EMIT wheelScrolled(dx, dy);
    }
    event->accept();
}

void ProtonGlCanvas::keyPressEvent(QKeyEvent *event) {
    if (!event->isAutoRepeat()) {
        const quint32 sc = event->nativeScanCode();
        if (sc >= 8) {
            Q_EMIT keyStateChanged(sc - 8, true);
        }
    }
    event->accept();
}

void ProtonGlCanvas::keyReleaseEvent(QKeyEvent *event) {
    if (!event->isAutoRepeat()) {
        const quint32 sc = event->nativeScanCode();
        if (sc >= 8) {
            Q_EMIT keyStateChanged(sc - 8, false);
        }
    }
    event->accept();
}

void ProtonGlCanvas::setFlipHorizontal(bool flip) {
    m_flipHorizontal = flip;
    update();
}

void ProtonGlCanvas::setUvCrop(const QRectF &crop) {
    if (crop.isValid() && crop.width() > 0.01 && crop.height() > 0.01) {
        m_uvCrop = crop;
    } else {
        m_uvCrop = QRectF(0.0, 0.0, 1.0, 1.0);
    }
    update();
}

void ProtonGlCanvas::setOverlayMessage(const QString &msg) {
    {
        QMutexLocker lock(&m_mutex);
        m_overlayMsg = msg;
    }
    update();
}

void ProtonGlCanvas::initializeGL() {
    initializeOpenGLFunctions();
    if (context()) {
        connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ProtonGlCanvas::cleanupGl,
                static_cast<Qt::ConnectionType>(Qt::DirectConnection | Qt::UniqueConnection));
    }
    if (m_texId != 0) {
        glDeleteTextures(1, &m_texId);
        m_texId = 0;
    }
    delete m_shader;
    m_shader = nullptr;
    {
        QMutexLocker lock(&m_mutex);
        m_texW = 0;
        m_texH = 0;
        m_frameDirty = m_latestFrame.valid();
    }
    glGenTextures(1, &m_texId);
    glBindTexture(GL_TEXTURE_2D, m_texId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    m_shader = new QOpenGLShaderProgram(this);
    m_shader->addShaderFromSourceCode(QOpenGLShader::Vertex,
        "attribute vec2 aPos;\n"
        "attribute vec2 aTex;\n"
        "varying vec2 vTex;\n"
        "void main() {\n"
        "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "    vTex = aTex;\n"
        "}\n");
    m_shader->addShaderFromSourceCode(QOpenGLShader::Fragment,
        "uniform sampler2D uTex;\n"
        "varying vec2 vTex;\n"
        "void main() {\n"
        "    vec4 c = texture2D(uTex, vTex);\n"
        "    gl_FragColor = vec4(c.b, c.g, c.r, 1.0);\n"
        "}\n");
    m_shader->link();
}

void ProtonGlCanvas::paintGL() {
    glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    QString overlay;
    bool hasTexture = false;
    int fw = 0, fh = 0;

    {
        QMutexLocker lock(&m_mutex);
        overlay = m_overlayMsg;
        if (m_latestFrame.valid()) {
            fw = m_latestFrame.width;
            fh = m_latestFrame.height;
            if (m_frameDirty && m_texId != 0) {
                glBindTexture(GL_TEXTURE_2D, m_texId);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                if (m_texW != fw || m_texH != fh) {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fw, fh, 0,
                                 GL_RGBA, GL_UNSIGNED_BYTE, m_latestFrame.bgraData.constData());
                    m_texW = fw;
                    m_texH = fh;
                } else {
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fw, fh,
                                    GL_RGBA, GL_UNSIGNED_BYTE, m_latestFrame.bgraData.constData());
                }
                m_frameDirty = false;
            }
            hasTexture = (m_texW > 0 && m_texH > 0);
        }
    }

    if (hasTexture && m_shader && m_shader->isLinked()) {
        const bool hasSubCrop = (m_uvCrop.x() > 0.001 || m_uvCrop.y() > 0.001 ||
                                 m_uvCrop.width() < 0.999 || m_uvCrop.height() < 0.999);
        const float wAspect = static_cast<float>(qMax(1, width())) / static_cast<float>(qMax(1, height()));
        const float effFw = static_cast<float>(fw) * static_cast<float>(m_uvCrop.width());
        const float effFh = static_cast<float>(qMax(1, fh)) * static_cast<float>(m_uvCrop.height());
        const float fAspect = effFw / qMax(1.0f, effFh);

        float sx = 1.0f, sy = 1.0f;
        if (!hasSubCrop) {
            if (m_scaleMode == ScaleMode::Fit) {
                if (fAspect > wAspect) sy = wAspect / fAspect;
                else sx = fAspect / wAspect;
            } else if (m_scaleMode == ScaleMode::Fill) {
                const float aspectDiff = qMax(fAspect / wAspect, wAspect / fAspect);
                // For modest aspect differences (e.g. 16:9 scene on a 16:10 display, 1.11x),
                // fill edge-to-edge without cropping so corner clocks/dates never overflow off-screen.
                // Larger mismatches (e.g. 21:9 ultrawide or portrait vs landscape) still center-crop cleanly.
                if (aspectDiff > 1.16f) {
                    if (fAspect > wAspect) sx = fAspect / wAspect;
                    else sy = wAspect / fAspect;
                }
            }
        }

        float u0 = static_cast<float>(m_uvCrop.left());
        float u1 = static_cast<float>(m_uvCrop.right());
        const float v0 = static_cast<float>(m_uvCrop.top());
        const float v1 = static_cast<float>(m_uvCrop.bottom());
        if (m_flipHorizontal) {
            std::swap(u0, u1);
        }

        const GLfloat verts[] = {
            -sx, -sy, u0, v1,
             sx, -sy, u1, v1,
            -sx,  sy, u0, v0,
             sx,  sy, u1, v0
        };

        m_shader->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_texId);
        m_shader->setUniformValue("uTex", 0);

        const int posLoc = m_shader->attributeLocation("aPos");
        const int texLoc = m_shader->attributeLocation("aTex");
        m_shader->enableAttributeArray(posLoc);
        m_shader->enableAttributeArray(texLoc);
        m_shader->setAttributeArray(posLoc, GL_FLOAT, verts, 2, 4 * sizeof(GLfloat));
        m_shader->setAttributeArray(texLoc, GL_FLOAT, verts + 2, 2, 4 * sizeof(GLfloat));
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        m_shader->disableAttributeArray(posLoc);
        m_shader->disableAttributeArray(texLoc);
        m_shader->release();
        return;
    }

    if (!overlay.isEmpty()) {
        QPainter painter(this);
        painter.setPen(QColor(180, 195, 210));
        QFont f = painter.font();
        f.setPointSize(13);
        painter.setFont(f);
        painter.drawText(rect().adjusted(60, 60, -60, -60), Qt::AlignCenter | Qt::TextWordWrap, overlay);
    }
}

// --- ProtonBridgeBackend ---

QString ProtonBridgeBackend::logFilePath() {
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                             + QStringLiteral("/wayloom");
    QDir().mkpath(cacheDir);
    ::chmod(cacheDir.toUtf8().constData(), 0700);
    return cacheDir + QStringLiteral("/proton-bridge.log");
}

QString ProtonBridgeBackend::appLogFilePath() {
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                             + QStringLiteral("/wayloom");
    QDir().mkpath(cacheDir);
    ::chmod(cacheDir.toUtf8().constData(), 0700);
    return cacheDir + QStringLiteral("/wayloom.log");
}

QString ProtonBridgeBackend::isolatedCompatDataPath() {
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                            + QStringLiteral("/wayloom/proton-compat");
    QDir().mkpath(dataDir);
    ::chmod(dataDir.toUtf8().constData(), 0700);
    return dataDir;
}

QString ProtonBridgeBackend::isolatedCompatDataPath(const ProtonRuntime &rt, const QString &screenSlug) {
    const QString base = isolatedCompatDataPath();
    const QString l = rt.name.toLower();
    QString family = QStringLiteral("proton");
    if (l.contains(QStringLiteral("ge-proton")) || l.contains(QStringLiteral("proton-ge"))) {
        family = QStringLiteral("ge");
    } else if (l.contains(QStringLiteral("dwproton")) || l.contains(QStringLiteral("dw-proton"))) {
        family = QStringLiteral("dw");
    } else if (l.contains(QStringLiteral("cachyos"))) {
        family = QStringLiteral("cachyos");
    } else if (l.contains(QStringLiteral("experimental"))) {
        family = QStringLiteral("exp");
    } else if (l.contains(QStringLiteral("hotfix"))) {
        family = QStringLiteral("hotfix");
    }
    QString slug = (rt.majorVersion > 0)
        ? QStringLiteral("%1-v%2").arg(family).arg(rt.majorVersion)
        : family;
    if (!screenSlug.isEmpty()) {
        QString cleanScr = screenSlug;
        cleanScr.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_"));
        if (!cleanScr.isEmpty()) {
            slug += QStringLiteral("__") + cleanScr;
        }
    }
    const QString subDir = base + QLatin1Char('/') + slug;
    QDir().mkpath(subDir);
    ::chmod(subDir.toUtf8().constData(), 0700);
    return subDir;
}

bool ProtonBridgeBackend::sceneContainsVideoTexture(const QString &wallpaperDir) {
    if (wallpaperDir.isEmpty()) {
        return false;
    }
    auto inspectTexHeader = [](const QByteArray &hdr) -> bool {
        if (hdr.size() < 26) {
            return false;
        }
        if (hdr.contains("ftyp")) {
            return true;
        }
        if (hdr.startsWith("TEXV")) {
            // Layout: "TEXV0005\0" (9) + "TEXI0001\0" (9) + uint32 format (4) + uint32 flags (4)
            const uint32_t flags = static_cast<uint8_t>(hdr[22])
                                 | (static_cast<uint32_t>(static_cast<uint8_t>(hdr[23])) << 8)
                                 | (static_cast<uint32_t>(static_cast<uint8_t>(hdr[24])) << 16)
                                 | (static_cast<uint32_t>(static_cast<uint8_t>(hdr[25])) << 24);
            if ((flags & 0x20u) != 0) { // TEX_FLAG_IS_VIDEO_TEXTURE
                return true;
            }
        }
        return false;
    };

    auto readU32 = [](QFile &f, uint32_t &out) -> bool {
        unsigned char b[4];
        if (f.read(reinterpret_cast<char *>(b), 4) != 4) {
            return false;
        }
        out = static_cast<uint32_t>(b[0])
            | (static_cast<uint32_t>(b[1]) << 8)
            | (static_cast<uint32_t>(b[2]) << 16)
            | (static_cast<uint32_t>(b[3]) << 24);
        return true;
    };

    const QString pkgPath = wallpaperDir + QStringLiteral("/scene.pkg");
    QFile pkg(pkgPath);
    if (pkg.open(QIODevice::ReadOnly)) {
        uint32_t vlen = 0, count = 0;
        if (readU32(pkg, vlen) && vlen <= 64 && pkg.seek(4 + vlen) && readU32(pkg, count) && count <= 100000) {
            struct PkgEntry {
                QString name;
                uint32_t offset = 0;
                uint32_t size = 0;
            };
            QVector<PkgEntry> texEntries;
            bool ok = true;
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t nlen = 0;
                if (!readU32(pkg, nlen) || nlen > 4096) {
                    ok = false;
                    break;
                }
                const QByteArray rawName = pkg.read(nlen);
                uint32_t off = 0, sz = 0;
                if (rawName.size() != static_cast<int>(nlen) || !readU32(pkg, off) || !readU32(pkg, sz)) {
                    ok = false;
                    break;
                }
                const QString name = QString::fromUtf8(rawName);
                const QString lower = name.toLower();
                if (lower.endsWith(QStringLiteral(".mp4")) || lower.endsWith(QStringLiteral(".webm"))) {
                    return true;
                }
                if (lower.endsWith(QStringLiteral(".tex")) && sz >= 64) {
                    texEntries.append({name, off, sz});
                }
            }
            if (ok) {
                const qint64 dataStart = pkg.pos();
                for (const auto &e : texEntries) {
                    if (pkg.seek(dataStart + static_cast<qint64>(e.offset))) {
                        const QByteArray hdr = pkg.read(qMin<qint64>(e.size, 160));
                        if (inspectTexHeader(hdr)) {
                            return true;
                        }
                    }
                }
            }
        }
    }

    // Also check unpacked materials/*.tex or loose video files
    QDir matDir(wallpaperDir + QStringLiteral("/materials"));
    if (matDir.exists()) {
        const QFileInfoList files = matDir.entryInfoList(
            {QStringLiteral("*.tex"), QStringLiteral("*.mp4"), QStringLiteral("*.webm")},
            QDir::Files);
        for (const QFileInfo &fi : files) {
            const QString ext = fi.suffix().toLower();
            if (ext == QLatin1String("mp4") || ext == QLatin1String("webm")) {
                return true;
            }
            QFile tf(fi.absoluteFilePath());
            if (tf.open(QIODevice::ReadOnly) && inspectTexHeader(tf.read(160))) {
                return true;
            }
        }
    }
    return false;
}

QString ProtonBridgeBackend::prepareColorFixedMfMediaEngine(const ProtonRuntime &rt, const QString &compatDir) {
    // Wine's mfmediaengine.dll has a CopySubresourceRegion fast path inside
    // media_engine_TransferVideoFrame that copies raw BGRA (DXGI_FORMAT_B8G8R8A8_UNORM)
    // bytes directly into Wallpaper Engine's RGBA (DXGI_FORMAT_R8G8B8A8_UNORM) target
    // texture without converting channels, causing blue/lavender skin tones on
    // embedded video-texture scenes. Bypassing that 6-byte jump falls through to
    // Wine's own D3D11 shader path (media_engine_transfer_to_d3d11_texture), which
    // converts B8G8R8A8_UNORM -> R8G8B8A8_UNORM properly in hardware via DXVK.
    if (rt.dirPath.isEmpty() || compatDir.isEmpty()) {
        return {};
    }

    QString srcDll;
    const QStringList candidates = {
        rt.dirPath + QStringLiteral("/files/lib/wine/x86_64-windows/mfmediaengine.dll"),
        rt.dirPath + QStringLiteral("/files/lib64/wine/x86_64-windows/mfmediaengine.dll"),
        rt.dirPath + QStringLiteral("/dist/lib64/wine/x86_64-windows/mfmediaengine.dll"),
        rt.dirPath + QStringLiteral("/dist/lib/wine/x86_64-windows/mfmediaengine.dll"),
    };
    for (const QString &c : candidates) {
        if (QFileInfo::exists(c)) {
            srcDll = c;
            break;
        }
    }
    if (srcDll.isEmpty()) {
        return {};
    }

    const QFileInfo srcInfo(srcDll);
    const QString stagedDll = compatDir + QStringLiteral("/wayloom_mfmediaengine.dll");
    const QString stampPath = compatDir + QStringLiteral("/wayloom_mfmediaengine.stamp");
    const QString expectedStamp = QStringLiteral("v1|%1|%2|%3")
                                      .arg(srcInfo.canonicalFilePath())
                                      .arg(srcInfo.size())
                                      .arg(srcInfo.lastModified().toMSecsSinceEpoch());

    auto syncToPrefixSystem32 = [&](const QString &dllPath) {
        const QString sys32Dir = compatDir + QStringLiteral("/pfx/drive_c/windows/system32");
        if (!QDir(sys32Dir).exists()) {
            return;
        }
        const QString target = sys32Dir + QStringLiteral("/mfmediaengine.dll");
        // Always unlink first so we NEVER follow a Proton symlink into Steam's Proton dir!
        ::unlink(target.toUtf8().constData());
        QFile::copy(dllPath, target);
    };

    if (QFileInfo::exists(stagedDll)) {
        QFile sf(stampPath);
        if (sf.open(QIODevice::ReadOnly | QIODevice::Text) &&
            QString::fromUtf8(sf.readAll()).trimmed() == expectedStamp) {
            syncToPrefixSystem32(stagedDll);
            return stagedDll;
        }
    }

    QFile inFile(srcDll);
    if (!inFile.open(QIODevice::ReadOnly)) {
        return {};
    }
    QByteArray data = inFile.readAll();
    inFile.close();
    if (data.size() < 512 || data[0] != 'M' || data[1] != 'Z') {
        return {};
    }

    auto readU16 = [&](int off) -> uint16_t {
        if (off < 0 || off + 2 > data.size()) return 0;
        const auto *p = reinterpret_cast<const uint8_t *>(data.constData() + off);
        return static_cast<uint16_t>(p[0] | (uint16_t(p[1]) << 8));
    };
    auto readU32 = [&](int off) -> uint32_t {
        if (off < 0 || off + 4 > data.size()) return 0;
        const auto *p = reinterpret_cast<const uint8_t *>(data.constData() + off);
        return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    };

    const int peOff = static_cast<int>(readU32(0x3c));
    if (peOff <= 0 || peOff + 24 > data.size() || data.mid(peOff, 4) != QByteArray("PE\0\0", 4)) {
        return {};
    }
    const uint16_t numSections = readU16(peOff + 6);
    const uint16_t optHdrSize = readU16(peOff + 20);
    const int secTableOff = peOff + 24 + optHdrSize;
    if (secTableOff + numSections * 40 > data.size()) {
        return {};
    }

    struct PeSection {
        QByteArray name;
        uint32_t vaddr = 0;
        uint32_t vsize = 0;
        uint32_t rawOff = 0;
        uint32_t rawSize = 0;
    };
    QVector<PeSection> sections;
    for (int i = 0; i < numSections; ++i) {
        const int o = secTableOff + i * 40;
        PeSection s;
        s.name = data.mid(o, 8);
        s.vsize = readU32(o + 8);
        s.vaddr = readU32(o + 12);
        s.rawSize = readU32(o + 16);
        s.rawOff = readU32(o + 20);
        sections.append(s);
    }

    auto fileOffToRva = [&](int foff) -> int64_t {
        for (const auto &s : sections) {
            if (foff >= static_cast<int>(s.rawOff) && foff < static_cast<int>(s.rawOff + s.rawSize)) {
                return static_cast<int64_t>(s.vaddr) + (foff - static_cast<int>(s.rawOff));
            }
        }
        return -1;
    };

    // Locate IID_ID3D11Texture2D = {6f15aaf2-d208-4e89-9ab4-489535d34f9c}
    static const uint8_t kIidD3D11Tex2D[16] = {
        0xf2, 0xaa, 0x15, 0x6f, 0x08, 0xd2, 0x89, 0x4e,
        0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c
    };
    const int iidFileOff = data.indexOf(QByteArray(reinterpret_cast<const char *>(kIidD3D11Tex2D), 16));
    if (iidFileOff < 0) {
        return {};
    }
    const int64_t iidRva = fileOffToRva(iidFileOff);
    if (iidRva < 0) {
        return {};
    }

    // Find the unique CopySubresourceRegion fast-path jump in media_engine_TransferVideoFrame
    QVector<int> patchOffsets;
    const auto *raw = reinterpret_cast<const uint8_t *>(data.constData());
    for (const auto &s : sections) {
        if (!s.name.startsWith(".text")) {
            continue;
        }
        const int start = static_cast<int>(s.rawOff);
        const int end = qMin<int>(data.size() - 64, static_cast<int>(s.rawOff + s.rawSize) - 64);
        for (int i = start; i < end; ++i) {
            // lea disp32(%rip), %rdx  -> 48 8d 15 <disp32>
            if (raw[i] == 0x48 && raw[i + 1] == 0x8d && raw[i + 2] == 0x15) {
                const int32_t disp = static_cast<int32_t>(readU32(i + 3));
                const int64_t nextRva = static_cast<int64_t>(s.vaddr) + (i + 7 - start);
                if (nextRva + disp != iidRva) {
                    continue;
                }
                // Expect QueryInterface call *(%rax) (ff 10) right after lea
                int qiCall = -1;
                for (int k = i + 7; k <= i + 12 && k + 2 <= end; ++k) {
                    if (raw[k] == 0xff && raw[k + 1] == 0x10) {
                        qiCall = k;
                        break;
                    }
                }
                if (qiCall < 0) {
                    continue;
                }
                // Within next 48 bytes, look for: mov 0x150(base), reg ; test reg, reg ; je rel32
                for (int k = qiCall + 2; k < qiCall + 48 && k + 14 <= end; ++k) {
                    if (raw[k] == 0x50 && raw[k + 1] == 0x01 && raw[k + 2] == 0x00 && raw[k + 3] == 0x00 &&
                        raw[k + 4] == 0x85 && (raw[k + 5] == 0xc0 || raw[k + 5] == 0xd2 || raw[k + 5] == 0xc9) &&
                        raw[k + 6] == 0x0f && raw[k + 7] == 0x84) {
                        const int32_t jeDisp = static_cast<int32_t>(readU32(k + 8));
                        if (jeDisp >= 0x80 && jeDisp <= 0x2000) {
                            // Confirm call rel32 (media_engine_transfer_to_d3d11_texture) follows within 48 bytes
                            bool hasCall = false;
                            for (int c = k + 12; c < k + 56 && c + 5 <= end; ++c) {
                                if (raw[c] == 0xe8) {
                                    hasCall = true;
                                    break;
                                }
                            }
                            if (hasCall) {
                                patchOffsets.append(k + 6);
                            }
                        }
                    }
                }
            }
        }
    }

    if (patchOffsets.size() != 1) {
        return {};
    }

    // 1) NOP out the 6-byte fast-path jump (0f 84 <rel32>)
    const int jeOff = patchOffsets.first();
    for (int j = 0; j < 6; ++j) {
        data[jeOff + j] = static_cast<char>(0x90);
    }

    // 2) Clear Wine's DOS-stub builtin marker so WINEDLLOVERRIDES="mfmediaengine=n" loads this isolated copy
    const QByteArray wineSig("Wine builtin DLL");
    const int sigOff = data.indexOf(wineSig);
    if (sigOff < 0 || sigOff > 256) {
        return {};
    }
    data.replace(sigOff, wineSig.size(), QByteArray("Wayloom colorfix"));

    const QString tmpDll = stagedDll + QStringLiteral(".tmp");
    QFile outFile(tmpDll);
    if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return {};
    }
    const qint64 written = outFile.write(data);
    outFile.close();
    if (written != data.size()) {
        QFile::remove(tmpDll);
        return {};
    }
    ::unlink(stagedDll.toUtf8().constData());
    if (!QFile::rename(tmpDll, stagedDll)) {
        QFile::remove(tmpDll);
        return {};
    }

    QFile sf(stampPath);
    if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        sf.write(expectedStamp.toUtf8());
        sf.write("\n");
    }

    syncToPrefixSystem32(stagedDll);
    return stagedDll;
}

namespace {
QString readWeVersionJson(const QString &dir) {
    QFile f(dir + QStringLiteral("/version.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return {};
    }
    return doc.object().value(QStringLiteral("version")).toString().trimmed();
}

int compareDotVersions(const QString &a, const QString &b) {
    const QStringList pa = a.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const QStringList pb = b.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const int n = qMax(pa.size(), pb.size());
    for (int i = 0; i < n; ++i) {
        const int va = (i < pa.size()) ? pa[i].toInt() : 0;
        const int vb = (i < pb.size()) ? pb[i].toInt() : 0;
        if (va != vb) {
            return (va > vb) ? 1 : -1;
        }
    }
    return 0;
}

bool shouldSkipShadowEntry(const QString &parentRel, const QString &name) {
    const QString lower = name.toLower();
    if (lower.endsWith(QStringLiteral(".mdmp")) ||
        lower.endsWith(QStringLiteral(".dxvk-cache")) ||
        lower.startsWith(QStringLiteral("blobs"))) {
        return true;
    }
    if (parentRel.isEmpty()) {
        return lower == QLatin1String("config.json") ||
               lower == QLatin1String("config_backups") ||
               lower == QLatin1String("log.txt") ||
               lower == QLatin1String("crash.txt") ||
               lower == QLatin1String("distribution");
    }
    if (parentRel.compare(QLatin1String("bin"), Qt::CaseInsensitive) == 0) {
        return lower == QLatin1String("playliststate.bin") ||
               lower == QLatin1String("playliststatetime.bin") ||
               lower == QLatin1String("workshopcache.json");
    }
    if (parentRel.compare(QLatin1String("projects"), Qt::CaseInsensitive) == 0) {
        return lower == QLatin1String("myprojects");
    }
    if (parentRel.compare(QLatin1String("ui"), Qt::CaseInsensitive) == 0) {
        return lower == QLatin1String("uicache") ||
               lower == QLatin1String("thumbnails");
    }
    if (parentRel.compare(QLatin1String("assets/materials/util"), Qt::CaseInsensitive) == 0) {
        return lower == QLatin1String("combine_hdr_upsample.json") ||
               lower == QLatin1String("combine_srgb.json");
    }
    return false;
}

QString normalizeSceneQuality(const QString &quality) {
    const QString q = quality.trimmed().toLower();
    if (q == QLatin1String("low") || q == QLatin1String("medium") ||
        q == QLatin1String("high") || q == QLatin1String("ultra")) {
        return q;
    }
    return QStringLiteral("high");
}

void hashRuntimeTree(const QString &dirPath,
                     const QString &relPrefix,
                     int depth,
                     QCryptographicHash &hash) {
    if (dirPath.isEmpty() || depth >= 16) {
        return;
    }
    const QByteArray dirBytes = dirPath.toUtf8();
    DIR *dir = ::opendir(dirBytes.constData());
    if (!dir) {
        return;
    }
    const int dfd = ::dirfd(dir);

    struct EntryInfo {
        QByteArray rawName;
        QString name;
        bool isRealDir = false;
        uint8_t typeTag = 0; // 1=dir, 2=symlink, 3=reg/other
        qint64 size = 0;
        qint64 mtimeSec = 0;
        qint64 mtimeNsec = 0;
    };
    QVector<EntryInfo> entries;
    while (struct dirent *ent = ::readdir(dir)) {
        const char *cname = ent->d_name;
        if (cname[0] == '.' && (cname[1] == '\0' || (cname[1] == '.' && cname[2] == '\0'))) {
            continue;
        }
        const QByteArray rawName(cname);
        const QString name = QString::fromUtf8(rawName);
        if (shouldSkipShadowEntry(relPrefix, name)) {
            continue;
        }
        struct stat st {};
        if (::fstatat(dfd, cname, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            continue;
        }
        EntryInfo ei;
        ei.rawName = rawName;
        ei.name = name;
        if (S_ISDIR(st.st_mode)) {
            ei.isRealDir = true;
            ei.typeTag = 1;
        } else if (S_ISLNK(st.st_mode)) {
            ei.typeTag = 2;
            ei.size = static_cast<qint64>(st.st_size);
            ei.mtimeSec = static_cast<qint64>(st.st_mtim.tv_sec);
            ei.mtimeNsec = static_cast<qint64>(st.st_mtim.tv_nsec);
        } else {
            ei.typeTag = 3;
            ei.size = static_cast<qint64>(st.st_size);
            ei.mtimeSec = static_cast<qint64>(st.st_mtim.tv_sec);
            ei.mtimeNsec = static_cast<qint64>(st.st_mtim.tv_nsec);
        }
        entries.append(std::move(ei));
    }
    ::closedir(dir);

    std::sort(entries.begin(), entries.end(), [](const EntryInfo &a, const EntryInfo &b) {
        return a.rawName < b.rawName;
    });

    const QByteArray prefixBytes = relPrefix.toUtf8();
    hash.addData("D:");
    hash.addData(prefixBytes);
    hash.addData("\n");
    for (const EntryInfo &ei : entries) {
        char meta[96];
        const int n = std::snprintf(meta, sizeof(meta), "%u:%lld:%lld:%lld:",
                                    static_cast<unsigned>(ei.typeTag),
                                    static_cast<long long>(ei.size),
                                    static_cast<long long>(ei.mtimeSec),
                                    static_cast<long long>(ei.mtimeNsec));
        if (n > 0) {
            hash.addData(QByteArrayView(meta, n));
        }
        hash.addData(ei.rawName);
        hash.addData("\n");
        if (ei.isRealDir) {
            const QString childPath = dirPath + QLatin1Char('/') + ei.name;
            const QString childRel = relPrefix.isEmpty() ? ei.name : (relPrefix + QLatin1Char('/') + ei.name);
            hashRuntimeTree(childPath, childRel, depth + 1, hash);
        }
    }
}

QString computeRuntimeStamp(const QString &steamWeDir,
                            const QString &exeName,
                            bool useDist,
                            const QString &rootVer,
                            const QString &distVer) {
    static constexpr int kLayoutVersion = 4;
    QCryptographicHash baseHash(QCryptographicHash::Sha256);
    hashRuntimeTree(steamWeDir, QString(), 0, baseHash);

    QCryptographicHash distHash(QCryptographicHash::Sha256);
    if (useDist) {
        hashRuntimeTree(steamWeDir + QStringLiteral("/distribution"), QString(), 0, distHash);
    }

    const QStringList parts = {
        QStringLiteral("v=%1").arg(kLayoutVersion),
        QStringLiteral("dir=%1").arg(steamWeDir),
        QStringLiteral("exe=%1").arg(exeName),
        QStringLiteral("dist=%1").arg(useDist ? 1 : 0),
        QStringLiteral("rver=%1").arg(rootVer),
        QStringLiteral("dver=%1").arg(distVer),
        QStringLiteral("base=%1").arg(QString::fromLatin1(baseHash.result().toHex())),
        QStringLiteral("overlay=%1").arg(useDist ? QString::fromLatin1(distHash.result().toHex())
                                                 : QStringLiteral("-")),
    };
    return parts.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

bool isRealDirectory(const QString &path) {
    struct stat st {};
    return ::lstat(path.toUtf8().constData(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool ensureSymlinkTarget(const QString &linkPath, const QString &targetPath) {
    const QByteArray linkBytes = linkPath.toUtf8();
    const QByteArray targetBytes = targetPath.toUtf8();
    struct stat st {};
    if (::lstat(linkBytes.constData(), &st) == 0) {
        if (S_ISLNK(st.st_mode)) {
            QByteArray buf(4096, '\0');
            const ssize_t len = ::readlink(linkBytes.constData(), buf.data(), buf.size() - 1);
            if (len > 0 && QByteArray(buf.constData(), len) == targetBytes) {
                return true;
            }
            ::unlink(linkBytes.constData());
        } else if (S_ISDIR(st.st_mode)) {
            QDir(linkPath).removeRecursively();
        } else {
            ::unlink(linkBytes.constData());
        }
    }
    return ::symlink(targetBytes.constData(), linkBytes.constData()) == 0;
}

void pruneStaleSymlinkSubtree(const QString &dirPath, int depth) {
    if (depth >= 16) {
        return;
    }
    const QDir::Filters flags = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System;
    for (const QFileInfo &e : QDir(dirPath).entryInfoList(flags)) {
        const QByteArray p = e.absoluteFilePath().toUtf8();
        struct stat st {};
        if (::lstat(p.constData(), &st) != 0) {
            continue;
        }
        if (S_ISLNK(st.st_mode)) {
            ::unlink(p.constData());
        } else if (S_ISDIR(st.st_mode)) {
            pruneStaleSymlinkSubtree(e.absoluteFilePath(), depth + 1);
        }
    }
    ::rmdir(dirPath.toUtf8().constData());
}

bool syncRuntimeOverlayDir(const QString &baseDir,
                           const QString &overlayDir,
                           const QString &outDir,
                           const QString &relPrefix,
                           int depth) {
    // If migrating from an older symlinked directory (e.g. we-runtime/assets -> steam/assets),
    // unlink the symlink first so mkpath creates a real isolated directory.
    {
        struct stat outSt {};
        const QByteArray outBytes = outDir.toUtf8();
        if (::lstat(outBytes.constData(), &outSt) == 0 && S_ISLNK(outSt.st_mode)) {
            ::unlink(outBytes.constData());
        }
    }
    if (!QDir().mkpath(outDir)) {
        return false;
    }
    if (depth == 0) {
        ::chmod(outDir.toUtf8().constData(), 0700);
    }

    QSet<QString> names;
    const QDir::Filters listFlags = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden;
    if (!baseDir.isEmpty() && QFileInfo(baseDir).isDir()) {
        for (const QString &e : QDir(baseDir).entryList(listFlags)) {
            if (!shouldSkipShadowEntry(relPrefix, e)) {
                names.insert(e);
            }
        }
    }
    const bool hasOverlayDir = !overlayDir.isEmpty() && QFileInfo(overlayDir).isDir();
    if (hasOverlayDir) {
        for (const QString &e : QDir(overlayDir).entryList(listFlags)) {
            if (!shouldSkipShadowEntry(relPrefix, e)) {
                names.insert(e);
            }
        }
    }

    // Prune stale or broken symlinks (and directories that only held stale symlinks)
    // that no longer exist in Steam's install/distribution tree, while preserving
    // runtime-generated files/caches (blobsSM*, config.json, log.txt, etc.).
    for (const QFileInfo &existing : QDir(outDir).entryInfoList(listFlags | QDir::System)) {
        const QString ename = existing.fileName();
        if (names.contains(ename)) {
            continue;
        }
        const QString fullPath = existing.absoluteFilePath();
        struct stat est {};
        if (::lstat(fullPath.toUtf8().constData(), &est) != 0) {
            continue;
        }
        if (S_ISLNK(est.st_mode)) {
            ::unlink(fullPath.toUtf8().constData());
        } else if (S_ISDIR(est.st_mode) && !shouldSkipShadowEntry(relPrefix, ename)) {
            pruneStaleSymlinkSubtree(fullPath, depth + 1);
        }
    }

    for (const QString &name : names) {
        const QString basePath = baseDir.isEmpty() ? QString() : (baseDir + QLatin1Char('/') + name);
        const QString overlayPath = hasOverlayDir ? (overlayDir + QLatin1Char('/') + name) : QString();
        const QString outPath = outDir + QLatin1Char('/') + name;
        const QString childRel = relPrefix.isEmpty() ? name : (relPrefix + QLatin1Char('/') + name);

        const QFileInfo baseFi(basePath);
        const QFileInfo overlayFi(overlayPath);
        const bool baseExists = !basePath.isEmpty() && (baseFi.exists() || baseFi.isSymLink());
        const bool overlayExists = hasOverlayDir && (overlayFi.exists() || overlayFi.isSymLink());
        const bool baseIsRealDir = baseExists && baseFi.isDir() && !baseFi.isSymLink();
        const bool overlayIsRealDir = overlayExists && overlayFi.isDir() && !overlayFi.isSymLink();

        // Materialize EVERY real directory inside we-runtime/ (zero directory symlinks pointing
        // into Steam's wallpaper_engine/), so Wallpaper Engine can never create shader blobs,
        // caches, logs, or dumps inside Steam's directory. Only read-only files are symlinked.
        if ((baseIsRealDir || overlayIsRealDir) && depth < 16) {
            const QString nextBase = baseIsRealDir ? basePath : QString();
            const QString nextOverlay = overlayIsRealDir ? overlayPath : QString();
            if (!syncRuntimeOverlayDir(nextBase, nextOverlay, outPath, childRel, depth + 1)) {
                return false;
            }
        } else if (baseExists || overlayExists) {
            const QString target = overlayExists ? overlayPath : basePath;
            if (!ensureSymlinkTarget(outPath, target)) {
                return false;
            }
        }
    }
    return true;
}

bool writeRegularFileAtomic(const QString &path, const QByteArray &bytes) {
    const QString tmpPath = path + QStringLiteral(".tmp.%1").arg(::getpid());
    const QByteArray tmpBytes = tmpPath.toUtf8();
    ::unlink(tmpBytes.constData());
    const int fd = ::open(tmpBytes.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    qint64 off = 0;
    while (off < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.constData() + off, static_cast<size_t>(bytes.size() - off));
        if (n <= 0) {
            ::close(fd);
            ::unlink(tmpBytes.constData());
            return false;
        }
        off += n;
    }
    ::fsync(fd);
    ::close(fd);
    const QByteArray dstBytes = path.toUtf8();
    struct stat st {};
    if (::lstat(dstBytes.constData(), &st) == 0 && S_ISLNK(st.st_mode)) {
        ::unlink(dstBytes.constData());
    }
    if (::rename(tmpBytes.constData(), dstBytes.constData()) != 0) {
        ::unlink(tmpBytes.constData());
        return false;
    }
    return true;
}
} // namespace

QString ProtonBridgeBackend::prepareIsolatedRuntimeDir(const QString &steamWeExe,
                                                       const QString &compatDir,
                                                       QString *resolvedVersionOut,
                                                       bool *usedDistributionOut) {
    if (resolvedVersionOut) resolvedVersionOut->clear();
    if (usedDistributionOut) *usedDistributionOut = false;

    const QFileInfo exeInfo(steamWeExe);
    const QString steamWeDir = exeInfo.absolutePath();
    const QString exeName = exeInfo.fileName();
    if (steamWeDir.isEmpty() || exeName.isEmpty() || compatDir.isEmpty() || !exeInfo.exists()) {
        return steamWeExe;
    }

    // Steam stages Wallpaper Engine updates into <weDir>/distribution/ while updating
    // assets/shaders/ in place. Without overlaying distribution/, launching root wallpaper64.exe
    // directly on Linux runs an older binary against newer shaders (e.g. missing uniform
    // g_ParticleNearFadePlane in 2.8.52 vs 2.9.x genericparticle.geom), clipping or hiding
    // smoke/flame/fog particle layers. Stage an isolated symlink overlay inside compatDir so
    // Steam's wallpaper_engine directory is never modified.
    const QString distDir = steamWeDir + QStringLiteral("/distribution");
    const QString distExe = distDir + QLatin1Char('/') + exeName;
    const QString rootVer = readWeVersionJson(steamWeDir);
    const QString distVer = readWeVersionJson(distDir);
    bool useDist = false;
    if (QFileInfo::exists(distExe)) {
        const int cmp = (!distVer.isEmpty() && !rootVer.isEmpty()) ? compareDotVersions(distVer, rootVer) : 0;
        if ((!distVer.isEmpty() && rootVer.isEmpty()) || cmp > 0) {
            useDist = true;
        } else if (cmp == 0 && QFileInfo(distExe).lastModified() >= exeInfo.lastModified()) {
            useDist = true;
        }
    }

    const QString runtimeDir = compatDir + QStringLiteral("/we-runtime");
    const QString stagedExe = runtimeDir + QLatin1Char('/') + exeName;
    const QString stampPath = runtimeDir + QStringLiteral("/.wayloom-runtime-stamp");
    const QString expectedStamp = computeRuntimeStamp(steamWeDir, exeName, useDist, rootVer, distVer);

    bool needSync = true;
    {
        QFile sf(stampPath);
        if (sf.open(QIODevice::ReadOnly) &&
            QString::fromUtf8(sf.readAll()) == expectedStamp &&
            QFileInfo::exists(stagedExe) &&
            isRealDirectory(runtimeDir + QStringLiteral("/assets")) &&
            isRealDirectory(runtimeDir + QStringLiteral("/assets/shaders")) &&
            isRealDirectory(runtimeDir + QStringLiteral("/bin"))) {
            needSync = false;
        }
    }

    if (needSync) {
        if (!syncRuntimeOverlayDir(steamWeDir, useDist ? distDir : QString(), runtimeDir, QString(), 0)) {
            return steamWeExe;
        }
        writeRegularFileAtomic(stampPath, expectedStamp.toUtf8());
    }

    // Seed isolated config.json from Steam's read-only config.json if missing (never symlink!)
    const QString isolatedCfg = runtimeDir + QStringLiteral("/config.json");
    struct stat cfgSt {};
    const bool cfgIsRegular = (::lstat(isolatedCfg.toUtf8().constData(), &cfgSt) == 0 && S_ISREG(cfgSt.st_mode));
    if (!cfgIsRegular) {
        QFile srcCfg(steamWeDir + QStringLiteral("/config.json"));
        if (srcCfg.open(QIODevice::ReadOnly)) {
            writeRegularFileAtomic(isolatedCfg, srcCfg.readAll());
        }
    }

    // On Windows, Wallpaper Engine renders HDR scenes into a DXGI_FORMAT_R16G16B16A16_FLOAT
    // scRGB swapchain and applies sRGB->Linear (lin(albedo) = pow(v, 2.4)) in combine_hdr.frag
    // and passthroughsrgb.frag, relying on Windows DWM to re-encode scRGB Linear->sRGB on display.
    // Under Linux/Proton SDR swapchains (VK_FORMAT_B8G8R8A8_UNORM), there is no DWM scRGB pass,
    // so that lin() call crushes every HDR scene by pow(v, 2.4). Stage Wallpaper Engine's own
    // LINEAR: 1 combo (saturate(albedo + bloom) directly in sRGB) and passthrough in isolated
    // we-runtime/assets/materials/util/ without touching Steam's folder.
    {
        const QString utilDir = runtimeDir + QStringLiteral("/assets/materials/util");
        if (isRealDirectory(utilDir) || QDir().mkpath(utilDir)) {
            auto ensureRegularContent = [](const QString &path, const QByteArray &want) {
                struct stat st {};
                const bool isReg = (::lstat(path.toUtf8().constData(), &st) == 0 && S_ISREG(st.st_mode));
                if (isReg && st.st_size == want.size()) {
                    QFile f(path);
                    if (f.open(QIODevice::ReadOnly) && f.readAll() == want) {
                        return;
                    }
                }
                writeRegularFileAtomic(path, want);
            };
            static const QByteArray kCombineHdrLinear(
                "{\n"
                "\t\"passes\": [{\n"
                "\t\t\"shader\": \"combine_hdr\",\n"
                "\t\t\"cullmode\": \"nocull\",\n"
                "\t\t\"depthtest\": \"disabled\",\n"
                "\t\t\"depthwrite\": \"disabled\",\n"
                "\t\t\"textures\": [\"_rt_FullFrameBuffer\"],\n"
                "\t\t\"combos\": {\n"
                "\t\t\t\"LINEAR\": 1\n"
                "\t\t}\n"
                "\t}]\n"
                "}\n");
            static const QByteArray kCombineSrgbPassthrough(
                "{\n"
                "\t\"passes\": [{\n"
                "\t\t\"shader\": \"passthrough\",\n"
                "\t\t\"cullmode\": \"nocull\",\n"
                "\t\t\"depthtest\": \"disabled\",\n"
                "\t\t\"depthwrite\": \"disabled\",\n"
                "\t\t\"textures\": [\"_rt_FullFrameBuffer\"]\n"
                "\t}]\n"
                "}\n");
            ensureRegularContent(utilDir + QStringLiteral("/combine_hdr_upsample.json"), kCombineHdrLinear);
            ensureRegularContent(utilDir + QStringLiteral("/combine_srgb.json"), kCombineSrgbPassthrough);
        }
    }

    if (!QFileInfo::exists(stagedExe)) {
        return steamWeExe;
    }

    if (resolvedVersionOut) {
        *resolvedVersionOut = useDist && !distVer.isEmpty() ? distVer : rootVer;
    }
    if (usedDistributionOut) {
        *usedDistributionOut = useDist;
    }
    return stagedExe;
}

bool ProtonBridgeBackend::syncIsolatedWeConfig(const QString &steamWeDir,
                                               const QString &runtimeDir,
                                               int fpsLimit,
                                               const QString &sceneQuality) {
    if (runtimeDir.isEmpty()) {
        return false;
    }
    const int clampedFps = qBound(10, fpsLimit, 240);
    const QString quality = normalizeSceneQuality(sceneQuality);
    const QString isolatedCfgPath = runtimeDir + QStringLiteral("/config.json");

    auto loadJsonObject = [](const QString &path, QJsonObject &out) -> bool {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            return false;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject()) {
            return false;
        }
        out = doc.object();
        return true;
    };

    QJsonObject root;
    struct stat cfgSt {};
    const bool hasRegularIsolated =
        (::lstat(isolatedCfgPath.toUtf8().constData(), &cfgSt) == 0 && S_ISREG(cfgSt.st_mode));
    if (!hasRegularIsolated || !loadJsonObject(isolatedCfgPath, root)) {
        if (!steamWeDir.isEmpty()) {
            loadJsonObject(steamWeDir + QStringLiteral("/config.json"), root);
        }
    }

    // Collect every Windows user profile key that Wallpaper Engine might look up via GetUserName():
    // Proton/umu-run defaults to "steamuser"; custom Wine runners may use $USER; also preserve any
    // existing user blocks carried over from Steam's read-only config.json.
    QSet<QString> userKeys;
    userKeys.insert(QStringLiteral("steamuser"));
    const QString hostUser = qEnvironmentVariable("USER").trimmed();
    if (!hostUser.isEmpty() && !hostUser.startsWith(QLatin1Char('?'))) {
        userKeys.insert(hostUser);
    }
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        if (!it.key().startsWith(QLatin1Char('?')) && it.value().isObject()) {
            const QJsonObject cand = it.value().toObject();
            if (cand.contains(QStringLiteral("general"))) {
                userKeys.insert(it.key());
            }
        }
    }

    for (const QString &uk : userKeys) {
        QJsonObject profile = root.value(uk).toObject();
        QJsonObject general = profile.value(QStringLiteral("general")).toObject();
        QJsonObject user = general.value(QStringLiteral("user")).toObject();
        const bool isFreshUser = user.isEmpty();

        user.insert(QStringLiteral("fps"), clampedFps);
        user.insert(QStringLiteral("highprecisiontimer"), true);
        user.insert(QStringLiteral("safemode"), false);
        user.insert(QStringLiteral("resolution"), QStringLiteral("full"));
        user.insert(QStringLiteral("preset"), quality);

        // Apply Wayloom's scene quality preset without wasting GPU on MSAA/PCSS in balanced modes:
        // - low:    HDR/postprocessing off, reflections off, lightest GPU load
        // - medium: HDR enabled (only runs on hdr:true scenes, 0 cost on SDR), no MSAA/SSAO/PCSS
        // - high:   HDR enabled, high shadows/volumetrics/SSAO (3D scenes only), no wasteful MSAA
        // - ultra:  full Wallpaper Engine Ultra (HDR + MSAA 2x + PCSS + Ultra shadows/SSAO/volumetrics)
        if (quality == QLatin1String("low")) {
            user.insert(QStringLiteral("msaa"), QStringLiteral("none"));
            user.insert(QStringLiteral("postprocessing"), QStringLiteral("disabled"));
            user.insert(QStringLiteral("reflection"), false);
            user.insert(QStringLiteral("shadows"), QStringLiteral("low"));
            user.insert(QStringLiteral("pcss"), false);
            user.insert(QStringLiteral("ssao"), QStringLiteral("disabled"));
            user.insert(QStringLiteral("volumetrics"), QStringLiteral("low"));
        } else if (quality == QLatin1String("medium")) {
            user.insert(QStringLiteral("msaa"), QStringLiteral("none"));
            user.insert(QStringLiteral("postprocessing"), QStringLiteral("ultra"));
            user.insert(QStringLiteral("reflection"), true);
            user.insert(QStringLiteral("shadows"), QStringLiteral("medium"));
            user.insert(QStringLiteral("pcss"), false);
            user.insert(QStringLiteral("ssao"), QStringLiteral("disabled"));
            user.insert(QStringLiteral("volumetrics"), QStringLiteral("medium"));
        } else if (quality == QLatin1String("ultra")) {
            user.insert(QStringLiteral("msaa"), QStringLiteral("x2"));
            user.insert(QStringLiteral("postprocessing"), QStringLiteral("ultra"));
            user.insert(QStringLiteral("reflection"), true);
            user.insert(QStringLiteral("shadows"), QStringLiteral("ultra"));
            user.insert(QStringLiteral("pcss"), true);
            user.insert(QStringLiteral("ssao"), QStringLiteral("ultra"));
            user.insert(QStringLiteral("volumetrics"), QStringLiteral("ultra"));
        } else {
            user.insert(QStringLiteral("msaa"), QStringLiteral("none"));
            user.insert(QStringLiteral("postprocessing"), QStringLiteral("ultra"));
            user.insert(QStringLiteral("reflection"), true);
            user.insert(QStringLiteral("shadows"), QStringLiteral("high"));
            user.insert(QStringLiteral("pcss"), false);
            user.insert(QStringLiteral("ssao"), QStringLiteral("high"));
            user.insert(QStringLiteral("volumetrics"), QStringLiteral("high"));
        }

        if (isFreshUser) {
            user.insert(QStringLiteral("videoframework"), QStringLiteral("mfEngine"));
            user.insert(QStringLiteral("videohardwareacceleration"), true);
        }

        general.insert(QStringLiteral("user"), user);
        profile.insert(QStringLiteral("general"), general);
        if (!profile.contains(QStringLiteral("version"))) {
            profile.insert(QStringLiteral("version"), 5);
        }
        root.insert(uk, profile);
    }

    const QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Indented);
    return writeRegularFileAtomic(isolatedCfgPath, payload);
}

void ProtonBridgeBackend::cleanupIsolatedPrefix(const EnvironmentStatus &env,
                                                const QString &preferredProton,
                                                const QString &targetCompatDir) {
    const QString compatDir = targetCompatDir.isEmpty() ? isolatedCompatDataPath() : targetCompatDir;
    const QString pfxDir = compatDir + QStringLiteral("/pfx");

    // 1) Ask wineserver inside THIS prefix (never sibling monitors' prefixes) to shut down cleanly
    QString wineserverBin;
    for (const ProtonRuntime &rt : env.protonRuntimes) {
        if (!preferredProton.isEmpty() &&
            rt.protonScript != preferredProton && rt.dirPath != preferredProton && rt.name != preferredProton) {
            continue;
        }
        const QString c1 = rt.dirPath + QStringLiteral("/files/bin/wineserver");
        const QString c2 = rt.dirPath + QStringLiteral("/dist/bin/wineserver");
        if (QFileInfo::exists(c1)) { wineserverBin = c1; break; }
        if (QFileInfo::exists(c2)) { wineserverBin = c2; break; }
    }
    if (wineserverBin.isEmpty()) {
        for (const ProtonRuntime &rt : env.protonRuntimes) {
            const QString c1 = rt.dirPath + QStringLiteral("/files/bin/wineserver");
            const QString c2 = rt.dirPath + QStringLiteral("/dist/bin/wineserver");
            if (QFileInfo::exists(c1)) { wineserverBin = c1; break; }
            if (QFileInfo::exists(c2)) { wineserverBin = c2; break; }
        }
    }
    if (!wineserverBin.isEmpty()) {
        QStringList pfxTargets;
        if (QDir(pfxDir).exists()) {
            pfxTargets.append(pfxDir);
        }
        if (targetCompatDir.isEmpty()) {
            QDir baseDir(compatDir);
            const QFileInfoList subdirs = baseDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QFileInfo &sub : subdirs) {
                const QString subPfx = sub.absoluteFilePath() + QStringLiteral("/pfx");
                if (QDir(subPfx).exists()) {
                    pfxTargets.append(subPfx);
                }
            }
        }
        for (const QString &targetPfx : pfxTargets) {
            QProcess wsProc;
            QProcessEnvironment wsEnv = cleanHostEnvironment();
            wsEnv.insert(QStringLiteral("WINEPREFIX"), targetPfx);
            wsProc.setProcessEnvironment(wsEnv);
            wsProc.start(wineserverBin, {QStringLiteral("-k")});
            if (!wsProc.waitForFinished(800)) {
                wsProc.kill();
                wsProc.waitForFinished(200);
            }
        }
    }

    // 2) Surgically terminate ONLY processes belonging to THIS exact compatDir
    //    (null-terminated match prevents eDP-1 from killing DP-2 or vice versa).
    const pid_t selfPid = ::getpid();
    const QByteArray compatExact = QByteArray("STEAM_COMPAT_DATA_PATH=") + compatDir.toUtf8() + '\0';
    const QByteArray pfxExact = QByteArray("WINEPREFIX=") + pfxDir.toUtf8() + '\0';
    const QByteArray compatPrefix = QByteArray("STEAM_COMPAT_DATA_PATH=") + compatDir.toUtf8();
    const QByteArray pfxPrefix = QByteArray("WINEPREFIX=") + compatDir.toUtf8();
    const bool exactOnly = !targetCompatDir.isEmpty();

    auto findStalePids = [&]() {
        QVector<pid_t> pids;
        QDir procDir(QStringLiteral("/proc"));
        const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &entry : entries) {
            bool ok = false;
            const pid_t pid = static_cast<pid_t>(entry.toLongLong(&ok));
            if (!ok || pid <= 1 || pid == selfPid) {
                continue;
            }
            QFile envFile(QStringLiteral("/proc/%1/environ").arg(pid));
            if (!envFile.open(QIODevice::ReadOnly)) {
                continue;
            }
            const QByteArray raw = envFile.readAll();
            const bool matched = exactOnly
                ? (raw.contains(compatExact) || raw.contains(pfxExact))
                : (raw.contains(compatPrefix) || raw.contains(pfxPrefix));
            if (matched) {
                pids.append(pid);
            }
        }
        return pids;
    };

    const QVector<pid_t> stale = findStalePids();
    if (!stale.isEmpty()) {
        for (pid_t pid : stale) {
            ::kill(pid, SIGCONT);
            ::kill(pid, SIGTERM);
        }
        QThread::msleep(250);
        const QVector<pid_t> survivors = findStalePids();
        for (pid_t pid : survivors) {
            ::kill(pid, SIGKILL);
        }
        if (!survivors.isEmpty()) {
            QThread::msleep(120);
        }
    }
}

ProtonBridgeBackend::ProtonBridgeBackend(const EnvironmentStatus &env,
                                         const QString &screenName,
                                         const QString &preferredProton,
                                         const QString &preferredGpuPciId,
                                         bool useHeadlessGamescope,
                                         QObject *parent)
    : WallpaperBackend(parent)
    , m_env(env)
    , m_screenName(screenName)
    , m_preferredProton(preferredProton)
    , m_preferredGpuPciId(preferredGpuPciId)
    , m_useHeadlessGamescope(useHeadlessGamescope)
    , m_canvas(new ProtonGlCanvas())
    , m_captureTimer(new QTimer(this))
    , m_displayPollTimer(new QTimer(this))
    , m_frameWatchdogTimer(new QTimer(this))
    , m_crashWatchTimer(new QTimer(this))
    , m_freezeTimer(new QTimer(this))
    , m_audioGuardTimer(new QTimer(this))
    , m_fpsApplyTimer(new QTimer(this))
    , m_propsFlushTimer(new QTimer(this)) {
    qRegisterMetaType<wayloom::CapturedFrame>("wayloom::CapturedFrame");

    m_windowTitle = QStringLiteral("Wayloom_") + m_screenName;
    m_windowTitle.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_"));

    const QString cacheDir = QFileInfo(logFilePath()).absolutePath();
    m_displayHandshakeFile = cacheDir + QStringLiteral("/bridge_") + m_windowTitle + QStringLiteral(".display");
    m_cmdQueueFile = cacheDir + QStringLiteral("/cmd_") + m_windowTitle + QStringLiteral(".bat");
    m_propsTempFile = cacheDir + QStringLiteral("/props_") + m_windowTitle + QStringLiteral(".txt");

    connect(m_captureTimer, &QTimer::timeout, this, &ProtonBridgeBackend::onCaptureTick);
    connect(m_displayPollTimer, &QTimer::timeout, this, &ProtonBridgeBackend::onDetectDisplayTick);
    m_frameWatchdogTimer->setSingleShot(true);
    connect(m_frameWatchdogTimer, &QTimer::timeout, this, &ProtonBridgeBackend::onFrameWatchdog);
    m_crashWatchTimer->setInterval(1500);
    connect(m_crashWatchTimer, &QTimer::timeout, this, &ProtonBridgeBackend::onCrashWatchTick);
    m_freezeTimer->setSingleShot(true);
    m_freezeTimer->setInterval(140);
    connect(m_freezeTimer, &QTimer::timeout, this, &ProtonBridgeBackend::onFreezeTimer);
    m_audioGuardTimer->setInterval(1500);
    connect(m_audioGuardTimer, &QTimer::timeout, this, &ProtonBridgeBackend::onAudioGuardTick);
    m_fpsApplyTimer->setSingleShot(true);
    m_fpsApplyTimer->setInterval(600);
    connect(m_fpsApplyTimer, &QTimer::timeout, this, &ProtonBridgeBackend::onFpsApplyTimer);
    m_propsFlushTimer->setSingleShot(true);
    m_propsFlushTimer->setInterval(140);
    connect(m_propsFlushTimer, &QTimer::timeout, this, &ProtonBridgeBackend::flushPendingProperties);
    connect(&m_pwCapturer, &PipeWireFrameCapturer::frameReady,
            this, &ProtonBridgeBackend::onPipeWireFrame, Qt::QueuedConnection);
    connect(&m_pwCapturer, &PipeWireFrameCapturer::errorOccurred, this, [this](const QString &err) {
        appendLog(QStringLiteral("[Wayloom] PipeWire capture error: ") + err, false);
    });
    connect(&m_pwCapturer, &PipeWireFrameCapturer::logMessage, this, [this](const QString &msg) {
        appendLog(QStringLiteral("[Wayloom] ") + msg, false);
    });
    connect(&m_inputBridge, &GamescopeInputBridge::logMessage, this, [this](const QString &msg) {
        appendLog(QStringLiteral("[Wayloom] ") + msg, false);
    });
    connect(m_canvas, &ProtonGlCanvas::pointerMoved, this, [this](double nx, double ny) {
        m_inputBridge.sendPointerMoveNormalized(nx, ny);
    });
    connect(m_canvas, &ProtonGlCanvas::mouseButtonChanged, this, [this](uint32_t btn, bool pressed) {
        m_inputBridge.sendMouseButton(btn, pressed);
    });
    connect(m_canvas, &ProtonGlCanvas::wheelScrolled, this, [this](int dx, int dy) {
        m_inputBridge.sendScroll(dx, dy);
    });
    connect(m_canvas, &ProtonGlCanvas::keyStateChanged, this, [this](uint32_t evdevKey, bool pressed) {
        m_inputBridge.sendKey(evdevKey, pressed);
    });
}

ProtonBridgeBackend::~ProtonBridgeBackend() {
    stop();
}

ProtonRuntime ProtonBridgeBackend::selectProtonRuntime() const {
    const QString target = !m_forcedRuntimeScript.isEmpty() ? m_forcedRuntimeScript : m_preferredProton;
    if (!target.isEmpty()) {
        const QString canonicalTarget = QFileInfo(target).canonicalFilePath();
        for (const ProtonRuntime &rt : m_env.protonRuntimes) {
            if (rt.protonScript == target || rt.dirPath == target || rt.name == target ||
                (!canonicalTarget.isEmpty() && (rt.protonScript == canonicalTarget || rt.dirPath == canonicalTarget))) {
                return rt;
            }
        }
    }
    if (!m_env.protonRuntimes.isEmpty()) {
        return m_env.protonRuntimes.first();
    }
    return {};
}

QSet<QString> ProtonBridgeBackend::listCrashDumps(const QString &weDir) const {
    QSet<QString> dumps;
    if (weDir.isEmpty()) {
        return dumps;
    }
    QDir d(weDir);
    const QStringList entries = d.entryList({QStringLiteral("wallpaper64_*.mdmp"), QStringLiteral("wallpaper32_*.mdmp")},
                                            QDir::Files);
    for (const QString &e : entries) {
        dumps.insert(e);
    }
    return dumps;
}

QString ProtonBridgeBackend::findNewCrashDump() const {
    if (m_activeWeDir.isEmpty()) {
        return {};
    }
    const QSet<QString> now = listCrashDumps(m_activeWeDir);
    for (const QString &e : now) {
        if (!m_mdmpSnapshot.contains(e)) {
            return e;
        }
    }
    return {};
}

namespace {
QMutex g_claimedPwNodesMutex;
QSet<quint32> g_claimedPwNodes;

bool pidBelongsToBridge(pid_t pid, qint64 bridgePid) {
    if (pid <= 1 || bridgePid <= 1) {
        return false;
    }
    if (static_cast<qint64>(pid) == bridgePid) {
        return true;
    }
    const pid_t pgid = ::getpgid(pid);
    if (pgid > 1 && static_cast<qint64>(pgid) == bridgePid) {
        return true;
    }
    pid_t cur = pid;
    for (int hop = 0; hop < 8 && cur > 1; ++hop) {
        QFile statFile(QStringLiteral("/proc/%1/stat").arg(cur));
        if (!statFile.open(QIODevice::ReadOnly)) {
            break;
        }
        const QByteArray raw = statFile.readAll();
        const int closeParen = raw.lastIndexOf(')');
        if (closeParen < 0 || closeParen + 2 >= raw.size()) {
            break;
        }
        const QList<QByteArray> fields = raw.mid(closeParen + 2).split(' ');
        if (fields.size() < 2) {
            break;
        }
        bool ok = false;
        const pid_t ppid = static_cast<pid_t>(fields[1].toLongLong(&ok));
        if (!ok || ppid <= 1 || ppid == cur) {
            break;
        }
        if (static_cast<qint64>(ppid) == bridgePid) {
            return true;
        }
        cur = ppid;
    }
    return false;
}
} // namespace

void ProtonBridgeBackend::attachPipeWireNode(quint32 nodeId) {
    if (nodeId == 0 || m_pipewireNodeId != 0 || m_stopping) {
        return;
    }
    {
        QMutexLocker lock(&g_claimedPwNodesMutex);
        if (g_claimedPwNodes.contains(nodeId)) {
            appendLog(QStringLiteral("[Wayloom][%1] Ignoring already-claimed PipeWire node ID %2\n")
                          .arg(m_screenName).arg(nodeId), false);
            return;
        }
        g_claimedPwNodes.insert(nodeId);
    }
    m_pipewireNodeId = nodeId;
    appendLog(QStringLiteral("[Wayloom][%1] Attaching PipeWire capture to gamescope node ID %2\n")
                  .arg(m_screenName).arg(nodeId), false);
    if (m_pwCapturer.startNode(nodeId)) {
        m_displayPollTimer->stop();
        if (m_captureTimer->isActive()) {
            m_captureTimer->stop();
        }
        if (m_x11Capturer.isConnected()) {
            m_x11Capturer.disconnect();
        }
        if (!m_preserveCanvasOnRestart) {
            m_canvas->setOverlayMessage(
                QStringLiteral("PipeWire akışı bağlandı (node %1) — Wallpaper Engine kareleri bekleniyor...").arg(nodeId));
        }
        Q_EMIT statusMessage(QStringLiteral("[%1] Proton Köprüsü PipeWire akışına bağlandı (node %2)")
                                 .arg(m_screenName).arg(nodeId));
    } else {
        QMutexLocker lock(&g_claimedPwNodesMutex);
        g_claimedPwNodes.remove(nodeId);
        m_pipewireNodeId = 0;
    }
}

quint32 ProtonBridgeBackend::findGamescopePipeWireNodeForPid(qint64 bridgePid) {
    if (bridgePid <= 1) {
        return 0;
    }
    const QString pwDump = QStandardPaths::findExecutable(QStringLiteral("pw-dump"));
    if (pwDump.isEmpty()) {
        return 0;
    }
    QProcess proc;
    proc.setProcessEnvironment(cleanHostEnvironment());
    proc.start(pwDump, {});
    if (!proc.waitForFinished(1500)) {
        proc.kill();
        return 0;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput());
    if (!doc.isArray()) {
        return 0;
    }
    const QJsonArray objs = doc.array();

    // Map PipeWire Client ID -> kernel-verified client PID (pipewire.sec.pid / application.process.id)
    // so we NEVER attach to an external game running under another gamescope instance.
    QHash<int, pid_t> clientIdToPid;
    for (const QJsonValue &val : objs) {
        const QJsonObject obj = val.toObject();
        if (obj.value(QStringLiteral("type")).toString() != QLatin1String("PipeWire:Interface:Client")) {
            continue;
        }
        const int clientId = obj.value(QStringLiteral("id")).toInt(0);
        if (clientId <= 0) {
            continue;
        }
        const QJsonObject props = obj.value(QStringLiteral("info")).toObject()
                                      .value(QStringLiteral("props")).toObject();
        qint64 cpid = props.value(QStringLiteral("pipewire.sec.pid")).toVariant().toLongLong();
        if (cpid <= 1) {
            cpid = props.value(QStringLiteral("application.process.id")).toVariant().toLongLong();
        }
        if (cpid > 1) {
            clientIdToPid.insert(clientId, static_cast<pid_t>(cpid));
        }
    }

    QSet<quint32> claimedCopy;
    {
        QMutexLocker lock(&g_claimedPwNodesMutex);
        claimedCopy = g_claimedPwNodes;
    }
    quint32 bestId = 0;
    for (const QJsonValue &val : objs) {
        const QJsonObject obj = val.toObject();
        if (obj.value(QStringLiteral("type")).toString() != QLatin1String("PipeWire:Interface:Node")) {
            continue;
        }
        const QJsonObject props = obj.value(QStringLiteral("info")).toObject()
                                      .value(QStringLiteral("props")).toObject();
        const QString mediaClass = props.value(QStringLiteral("media.class")).toString();
        const QString nodeName = props.value(QStringLiteral("node.name")).toString();
        const QString appName = props.value(QStringLiteral("application.name")).toString();
        const QString mediaName = props.value(QStringLiteral("media.name")).toString();

        const bool isVideo = mediaClass.contains(QStringLiteral("Video"), Qt::CaseInsensitive);
        const bool isGamescope = nodeName.contains(QStringLiteral("gamescope"), Qt::CaseInsensitive) ||
                                 appName.contains(QStringLiteral("gamescope"), Qt::CaseInsensitive) ||
                                 mediaName.contains(QStringLiteral("gamescope"), Qt::CaseInsensitive);
        if (!isVideo || !isGamescope) {
            continue;
        }

        qint64 ownerPid = props.value(QStringLiteral("application.process.id")).toVariant().toLongLong();
        if (ownerPid <= 1) {
            const int clientId = props.value(QStringLiteral("client.id")).toVariant().toInt();
            ownerPid = static_cast<qint64>(clientIdToPid.value(clientId, 0));
        }
        if (ownerPid <= 1 || !pidBelongsToBridge(static_cast<pid_t>(ownerPid), bridgePid)) {
            continue;
        }

        const quint32 id = static_cast<quint32>(obj.value(QStringLiteral("id")).toInt(0));
        if (id > bestId && !claimedCopy.contains(id)) {
            bestId = id;
        }
    }
    return bestId;
}

quint32 ProtonBridgeBackend::queryGamescopePipeWireNode() const {
    if (!m_bridgeProcess || m_bridgeProcess->state() == QProcess::NotRunning) {
        return 0;
    }
    return findGamescopePipeWireNodeForPid(m_bridgeProcess->processId());
}

void ProtonBridgeBackend::appendLog(const QString &text, bool parseStream) {
    QFile f(logFilePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << text;
        if (!text.endsWith(QLatin1Char('\n'))) {
            ts << '\n';
        }
    }

    if (!parseStream) {
        return;
    }

    static const QRegularExpression pwNodeRe(QStringLiteral(R"(pipewire:.*node ID:\s*(\d+))"),
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression xwDispRe(QStringLiteral(R"(Starting Xwayland on\s+(:\d+))"));
    static const QRegularExpression wlDispRe(QStringLiteral(R"(wayland display '(gamescope-\d+)')"));

    m_pendingLineBuf.append(text);
    const QStringList lines = m_pendingLineBuf.split(QLatin1Char('\n'));
    m_pendingLineBuf = lines.last();

    for (int i = 0; i < lines.size() - 1; ++i) {
        const QString trimmed = lines[i].trimmed();
        if (trimmed.isEmpty()) continue;
        m_recentLogLines.append(trimmed);
        while (m_recentLogLines.size() > 50) {
            m_recentLogLines.removeFirst();
        }

        if (m_activeDisplay.isEmpty()) {
            const auto xm = xwDispRe.match(trimmed);
            if (xm.hasMatch()) {
                m_activeDisplay = xm.captured(1);
            }
        }

        if (m_gamescopeWaylandDisplay.isEmpty() && m_useHeadlessGamescope) {
            const auto wm = wlDispRe.match(trimmed);
            if (wm.hasMatch()) {
                m_gamescopeWaylandDisplay = wm.captured(1);
                if (!m_inputBridge.connectToGamescopeDisplay(m_gamescopeWaylandDisplay, m_targetSize)) {
                    const QString gsDisp = m_gamescopeWaylandDisplay;
                    QTimer::singleShot(350, this, [this, gsDisp]() {
                        if (!m_stopping && m_gamescopeWaylandDisplay == gsDisp && !m_inputBridge.isReady()) {
                            m_inputBridge.connectToGamescopeDisplay(gsDisp, m_targetSize);
                        }
                    });
                }
            }
        }

        if (m_pipewireNodeId == 0 && m_useHeadlessGamescope) {
            const auto pm = pwNodeRe.match(trimmed);
            if (pm.hasMatch()) {
                attachPipeWireNode(pm.captured(1).toUInt());
            }
        }

        if (!m_wallpaperSurfaceReady && m_useHeadlessGamescope) {
            if (trimmed.contains(QStringLiteral("wallpaper64.exe"), Qt::CaseInsensitive) ||
                trimmed.contains(QStringLiteral("wallpaper32.exe"), Qt::CaseInsensitive) ||
                trimmed.contains(QStringLiteral("webwallpaper"), Qt::CaseInsensitive)) {
                m_seenWeExeInWsi = true;
            }
            if (m_seenWeExeInWsi &&
                trimmed.contains(QStringLiteral("Created swapchain"), Qt::CaseInsensitive)) {
                m_wallpaperSurfaceReady = true;
                appendLog(QStringLiteral("[Wayloom][%1] Wallpaper Engine swapchain ready").arg(m_screenName), false);
            }
        }
    }
}

void ProtonBridgeBackend::onProcessOutput() {
    if (!m_bridgeProcess) {
        return;
    }
    const QString chunk = QString::fromUtf8(m_bridgeProcess->readAllStandardOutput());
    if (!chunk.isEmpty()) {
        appendLog(chunk);
    }
}

bool ProtonBridgeBackend::start(const WallpaperItem &item, const QSize &targetSize) {
    stop();
    m_currentItem = item;
    m_targetSize = targetSize.isValid() ? targetSize : QSize(1920, 1080);
    m_forcedRuntimeScript.clear();
    m_disableWineDmo = false;
    m_fallbackStage = 0;

    // Reset base playback properties for the new wallpaper
    m_flatProps = QJsonObject();
    m_flatProps.insert(QStringLiteral("volume"), m_volume);
    m_flatProps.insert(QStringLiteral("rate"), qRound(m_playbackSpeed * 100.0));

    // Proactive crash prevention for Scene wallpapers with embedded MP4 video textures:
    // Wine 11+ (Proton 11, Experimental 11, GE-Proton11, DW-Proton 11) hits an upstream
    // Media Foundation 0xC0000005 crash in wallpaper64.exe (+0xF169D) when opening video-texture
    // IMFMediaSource wrappers. If a Wine 10/9 runtime (ideally GE-Proton10-xx) is installed,
    // route directly to it with its own isolated compat prefix so video textures render at 60 FPS
    // with zero crash delay. Otherwise, fall back to winedmo=d safe mode so it never crashes.
    const ProtonRuntime initialRt = selectProtonRuntime();
    if (initialRt.majorVersion >= 11 && sceneContainsVideoTexture(item.dirPath)) {
        const ProtonRuntime safeRt = ProtonFinder::findBestVideoTextureSafeRuntime(m_env.protonRuntimes);
        if (!safeRt.protonScript.isEmpty()) {
            m_forcedRuntimeScript = safeRt.protonScript;
            m_fallbackStage = 1;
            Q_EMIT statusMessage(
                QStringLiteral("Video dokulu sahne algılandı — uyumlu %1 kullanılıyor (Wine 11 çökme koruması)")
                    .arg(safeRt.name));
        } else {
            m_disableWineDmo = true;
            m_fallbackStage = 2;
            Q_EMIT statusMessage(
                QStringLiteral("Video dokulu sahne güvenli modda açılıyor (tam video için GE-Proton 10 önerilir)"));
        }
    }

    return launchWithCurrentStrategy(false);
}

bool ProtonBridgeBackend::launchWithCurrentStrategy(bool appendLogFile, bool preserveCanvasFrame) {
    stopBridgeRuntimeOnly();
    m_stopping = false;
    m_preserveCanvasOnRestart = preserveCanvasFrame;
    m_fpsDeferredWhilePaused = false;
    m_appliedFpsLimit = m_fpsLimit;
    m_appliedQualityPreset = m_qualityPreset;

    const ProtonRuntime rt = selectProtonRuntime();
    if (m_env.wallpaperEngineExe.isEmpty() || rt.protonScript.isEmpty()) {
        const QString msg = QStringLiteral("Proton Köprüsü için Steam Wallpaper Engine ve bir Proton sürümü gerekli.");
        m_canvas->setOverlayMessage(msg);
        Q_EMIT errorOccurred(msg);
        return false;
    }

    m_activeRuntime = rt;

    // Isolate Wine compat prefix per (Proton family/major, monitor) so multi-monitor Scene
    // wallpapers run simultaneously without killing each other's wineserver or wallpaper64.exe!
    const QString compatDir = isolatedCompatDataPath(rt, m_screenName);
    cleanupIsolatedPrefix(m_env, rt.protonScript, compatDir);
    m_activeCompatDir = compatDir;
    const QString steamWeDir = QFileInfo(m_env.wallpaperEngineExe).absolutePath();
    QString resolvedWeVersion;
    bool usedDistributionOverlay = false;
    const QString stagedWeExe = prepareIsolatedRuntimeDir(
        m_env.wallpaperEngineExe, compatDir, &resolvedWeVersion, &usedDistributionOverlay);
    const QString weDir = QFileInfo(stagedWeExe).absolutePath();
    const bool fpsConfigSynced = (weDir != steamWeDir) &&
        syncIsolatedWeConfig(steamWeDir, weDir, m_fpsLimit, m_qualityPreset);
    m_activeWeDir = weDir;
    m_activeWeExe = stagedWeExe;
    m_mdmpSnapshot = listCrashDumps(weDir);
    QFile::remove(m_displayHandshakeFile);
    QFile::remove(m_cmdQueueFile);
    QFile::remove(m_propsTempFile);

    // Prepare isolated mfmediaengine.dll BGRA->RGBA color-fix patch for Wine <= 10 runtimes
    QString colorFixDllPath;
    if (!m_disableWineDmo && rt.isVideoTextureSafe()) {
        colorFixDllPath = prepareColorFixedMfMediaEngine(rt, compatDir);
    }

    {
        QFile f(logFilePath());
        const QIODevice::OpenMode mode = appendLogFile
            ? (QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)
            : (QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text);
        if (f.open(mode)) {
            QTextStream ts(&f);
            ts << "\n=== Wayloom Proton Bridge Log (" << QDateTime::currentDateTime().toString(Qt::ISODate) << ") ===\n";
            ts << "Wallpaper : " << m_currentItem.title << "\n";
            ts << "Proton    : " << rt.name << " (major=" << rt.majorVersion
               << ", codecs=" << (rt.hasFullMediaCodecs ? "full" : "stock")
               << ", SLR=" << (rt.requiresSlr ? "yes" : "no") << ")\n";
            ts << "WE Engine : " << (resolvedWeVersion.isEmpty() ? QStringLiteral("unknown") : resolvedWeVersion)
               << (usedDistributionOverlay ? " (isolated distribution/ overlay)" : " (isolated runtime)") << "\n";
            ts << "FPS Limit : " << m_fpsLimit << " FPS"
               << (fpsConfigSynced ? " (isolated config.json + gamescope -r)" : " (gamescope -r)") << "\n";
            ts << "Quality   : " << m_qualityPreset
               << " (HDR=" << (m_qualityPreset == QLatin1String("low") ? "off" : "on-linear")
               << ", MSAA=" << (m_qualityPreset == QLatin1String("ultra") ? "x2" : "none") << ")\n";
            if (!m_forcedRuntimeScript.isEmpty()) {
                ts << "Strategy  : Auto-selected compatible runtime for embedded video-texture scene\n";
            }
            if (!colorFixDllPath.isEmpty()) {
                ts << "ColorFix  : Enabled (mfmediaengine D3D11 shader path — fixes BGRA/RGBA channel swap)\n";
            }
            if (m_disableWineDmo) {
                ts << "SafeMode  : WINEDLLOVERRIDES+=winedmo=d (Wine 11 crash guard)\n";
            }
            ts << "GPU PCI   : " << (m_preferredGpuPciId.isEmpty() ? QStringLiteral("(default/auto)") : m_preferredGpuPciId) << "\n";
            ts << "CompatDir : " << compatDir << " (isolated per Proton major)\n";
            ts << "umu-run   : " << (m_env.umuRunPath.isEmpty() ? "missing" : m_env.umuRunPath) << "\n";
            ts << "Gamescope : " << (m_useHeadlessGamescope && !m_env.gamescopePath.isEmpty() ? "headless + PipeWire" : "disabled") << "\n\n";
        }
    }
    m_recentLogLines.clear();
    m_pendingLineBuf.clear();
    m_pipewireNodeId = 0;
    m_receivedFrames = 0;
    m_visibleFrames = 0;
    m_lastMutedLogState = -1;
    m_seenWeExeInWsi = false;
    m_wallpaperSurfaceReady = false;
    m_deferredPauseScheduled = false;
    m_launchClock.start();

    QString linuxTarget = !m_currentItem.projectJsonPath.isEmpty()
        ? m_currentItem.projectJsonPath
        : m_currentItem.filePath;
    // Remap built-in default preset wallpapers under Steam's wallpaper_engine/ into the isolated
    // we-runtime/ mirror so compiled shader blobs stay out of Steam's directory.
    if (weDir != steamWeDir) {
        const QString canonicalSteamWeDir = QFileInfo(steamWeDir).canonicalFilePath();
        QString relUnderWe;
        if (linuxTarget.startsWith(steamWeDir + QLatin1Char('/'))) {
            relUnderWe = linuxTarget.mid(steamWeDir.size());
        } else if (!canonicalSteamWeDir.isEmpty() &&
                   linuxTarget.startsWith(canonicalSteamWeDir + QLatin1Char('/'))) {
            relUnderWe = linuxTarget.mid(canonicalSteamWeDir.size());
        }
        if (!relUnderWe.isEmpty()) {
            const QString remapped = weDir + relUnderWe;
            if (QFileInfo::exists(remapped)) {
                linuxTarget = remapped;
            }
        }
    }
    m_currentTargetFile = ProtonFinder::toWinePath(linuxTarget);

    if (!preserveCanvasFrame) {
        m_canvas->setOverlayMessage(QStringLiteral("Proton Köprüsü başlatılıyor: \"%1\"\n(%2 • İlk açılışta 10-20 sn sürebilir)")
                                        .arg(m_currentItem.title, rt.name));
    }

    QProcessEnvironment procEnv = cleanHostEnvironment();
    procEnv.insert(QStringLiteral("STEAM_COMPAT_CLIENT_INSTALL_PATH"), m_env.steamRoot);
    procEnv.insert(QStringLiteral("STEAM_COMPAT_DATA_PATH"), compatDir);
    // Keep STEAM_COMPAT_INSTALL_PATH on Steam's real install dir so pressure-vessel mounts
    // it even when located on an external Steam library and symlinks from we-runtime resolve.
    procEnv.insert(QStringLiteral("STEAM_COMPAT_INSTALL_PATH"), steamWeDir);
    procEnv.insert(QStringLiteral("SteamAppId"), QStringLiteral("431960"));
    procEnv.insert(QStringLiteral("SteamGameId"), QStringLiteral("431960"));
    procEnv.insert(QStringLiteral("GAMEID"), QStringLiteral("umu-431960"));
    procEnv.insert(QStringLiteral("PROTONPATH"), rt.dirPath);
    procEnv.insert(QStringLiteral("WINEPREFIX"), compatDir + QStringLiteral("/pfx"));
    procEnv.insert(QStringLiteral("WINEFSYNC"), QStringLiteral("1"));
    procEnv.insert(QStringLiteral("PROTON_NO_XIM"), QStringLiteral("1"));
    // Disable GE-Proton / umu-protonfixes so it never pops up a GTK Zenity
    // "Installing Game-Specific fixes, please wait..." dialog inside headless gamescope.
    procEnv.insert(QStringLiteral("PROTONFIXES_DISABLE"), QStringLiteral("1"));
    QStringList dllOverrides;
    const QString existingOverrides = procEnv.value(QStringLiteral("WINEDLLOVERRIDES"));
    if (!existingOverrides.isEmpty()) {
        dllOverrides << existingOverrides;
    }
    if (!colorFixDllPath.isEmpty()) {
        dllOverrides << QStringLiteral("mfmediaengine=n");
    }
    if (m_disableWineDmo) {
        dllOverrides << QStringLiteral("winedmo=d");
    }
    if (!dllOverrides.isEmpty()) {
        procEnv.insert(QStringLiteral("WINEDLLOVERRIDES"), dllOverrides.join(QLatin1Char(';')));
    }
    procEnv.insert(QStringLiteral("WE_DIR"), weDir);
    procEnv.insert(QStringLiteral("WE_EXE"), stagedWeExe);
    procEnv.insert(QStringLiteral("WE_TARGET"), m_currentTargetFile);
    procEnv.insert(QStringLiteral("WE_TITLE"), m_windowTitle);
    procEnv.insert(QStringLiteral("WE_W"), QString::number(m_targetSize.width()));
    procEnv.insert(QStringLiteral("WE_H"), QString::number(m_targetSize.height()));
    procEnv.insert(QStringLiteral("WAYLOOM_DISPLAY_FILE"), m_displayHandshakeFile);

    m_bridgeProcess = new QProcess(this);
    m_bridgeProcess->setWorkingDirectory(weDir);
    m_bridgeProcess->setProcessEnvironment(procEnv);
    m_bridgeProcess->setProcessChannelMode(QProcess::MergedChannels);
    m_bridgeProcess->setChildProcessModifier([]() {
        ::setpgid(0, 0);
    });
    connect(m_bridgeProcess, &QProcess::readyReadStandardOutput, this, &ProtonBridgeBackend::onProcessOutput);
    connect(m_bridgeProcess, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus) {
        onProcessOutput();
        appendLog(QStringLiteral("[Wayloom] Bridge process exited with code %1").arg(exitCode), false);
        if (!m_stopping) {
            m_displayPollTimer->stop();
            m_frameWatchdogTimer->stop();
            const QString tail = m_recentLogLines.isEmpty()
                ? QStringLiteral("Detaylar için Ayarlar -> Loglar sekmesine bakın.")
                : m_recentLogLines.mid(qMax(0, m_recentLogLines.size() - 4)).join(QLatin1Char('\n'));
            const QString err = QStringLiteral("Proton Köprüsü kapandı (kod %1):\n%2").arg(exitCode).arg(tail);
            m_canvas->setOverlayMessage(err);
            Q_EMIT errorOccurred(QStringLiteral("Proton Köprüsü kapandı (kod %1)").arg(exitCode));
        }
    });

    // Write a single-container Windows .bat with an in-container IPC command loop.
    // Validate paths against batch metacharacters/newlines (including '!') to prevent .bat injection.
    auto isSafeBatPath = [](const QString &p) -> bool {
        static const QRegularExpression unsafeRe(QStringLiteral(R"([\r\n"%&|<>^!])"));
        return !p.isEmpty() && !unsafeRe.match(p).hasMatch();
    };
    const QString cacheDir = QFileInfo(logFilePath()).absolutePath();
    const QString batLinuxPath = cacheDir + QStringLiteral("/launch_") + m_windowTitle + QStringLiteral(".bat");
    const QString batWinPath = ProtonFinder::toWinePath(batLinuxPath);
    const QString weExeWin = ProtonFinder::toWinePath(stagedWeExe);
    const QString cmdWinPath = ProtonFinder::toWinePath(m_cmdQueueFile);
    if (!isSafeBatPath(weExeWin) || !isSafeBatPath(m_currentTargetFile) || !isSafeBatPath(cmdWinPath)) {
        const QString err = QStringLiteral("Güvenlik uyarısı: Duvar kağıdı veya yol geçersiz karakterler içeriyor.");
        m_canvas->setOverlayMessage(err);
        Q_EMIT errorOccurred(err);
        return false;
    }
    {
        QFile bat(batLinuxPath);
        if (bat.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            bat.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            QTextStream ts(&bat);
            ts << "@echo off\r\n";
            ts << "setlocal DisableDelayedExpansion\r\n";
            if (!colorFixDllPath.isEmpty()) {
                const QString colorFixWin = ProtonFinder::toWinePath(colorFixDllPath);
                if (isSafeBatPath(colorFixWin)) {
                    // Always unlink Proton's symlink first before copying into isolated system32
                    ts << "del /f /q \"C:\\windows\\system32\\mfmediaengine.dll\" >nul 2>&1\r\n";
                    ts << "copy /y \"" << colorFixWin << "\" \"C:\\windows\\system32\\mfmediaengine.dll\" >nul 2>&1\r\n";
                }
            }
            ts << "start \"\" \"" << weExeWin << "\" -nobrowse\r\n";
            ts << "ping -n 4 127.0.0.1 >nul\r\n";
            ts << "\"" << weExeWin << "\" -control openWallpaper -file \"" << m_currentTargetFile
               << "\" -playInWindow \"" << m_windowTitle << "\" -width " << m_targetSize.width()
               << " -height " << m_targetSize.height() << "\r\n";
            ts << "ping -n 3 127.0.0.1 >nul\r\n";
            ts << "\"" << weExeWin << "\" -control " << (m_muted ? "mute" : "unmute") << "\r\n";
            ts << ":loop\r\n";
            ts << "if exist \"" << cmdWinPath << "\" (\r\n";
            ts << "    call \"" << cmdWinPath << "\"\r\n";
            ts << "    del /f /q \"" << cmdWinPath << "\" >nul 2>&1\r\n";
            ts << ")\r\n";
            ts << "ping -n 2 127.0.0.1 >nul\r\n";
            ts << "goto loop\r\n";
        }
    }

    // Pass all paths strictly via environment variables (zero string interpolation into /bin/sh -c)
    procEnv.insert(QStringLiteral("WAYLOOM_BAT"), batLinuxPath);
    procEnv.insert(QStringLiteral("WAYLOOM_BAT_WIN"), batWinPath);
    procEnv.insert(QStringLiteral("WAYLOOM_UMU"), m_env.umuRunPath);
    procEnv.insert(QStringLiteral("WAYLOOM_SNIPER"), m_env.sniperEntryPoint);
    procEnv.insert(QStringLiteral("WAYLOOM_PROTON"), rt.protonScript);
    procEnv.insert(QStringLiteral("WAYLOOM_REQ_SLR"), rt.requiresSlr ? QStringLiteral("1") : QStringLiteral("0"));
    m_bridgeProcess->setProcessEnvironment(procEnv);

    const QString shellScript = QStringLiteral(
        "cd \"$WE_DIR\" || exit 1\n"
        "printf '%s\\n' \"$DISPLAY\" > \"$WAYLOOM_DISPLAY_FILE\"\n"
        "echo \"[Wayloom] Single-container launch on DISPLAY=$DISPLAY\"\n"
        "if [ -n \"$WAYLOOM_UMU\" ]; then\n"
        "  exec \"$WAYLOOM_UMU\" cmd.exe /c \"$WAYLOOM_BAT_WIN\"\n"
        "elif [ \"$WAYLOOM_REQ_SLR\" = \"1\" ] && [ -n \"$WAYLOOM_SNIPER\" ]; then\n"
        "  exec \"$WAYLOOM_SNIPER\" --verb=waitforexitandrun -- \"$WAYLOOM_PROTON\" waitforexitandrun cmd.exe /c \"$WAYLOOM_BAT_WIN\"\n"
        "else\n"
        "  exec \"$WAYLOOM_PROTON\" run cmd.exe /c \"$WAYLOOM_BAT_WIN\"\n"
        "fi\n"
    );

    const bool canUseGamescope = m_useHeadlessGamescope && !m_env.gamescopePath.isEmpty();

    if (canUseGamescope) {
        QStringList gsArgs;
        gsArgs << QStringLiteral("--backend") << QStringLiteral("headless")
               << QStringLiteral("-W") << QString::number(m_targetSize.width())
               << QStringLiteral("-H") << QString::number(m_targetSize.height())
               << QStringLiteral("-w") << QString::number(m_targetSize.width())
               << QStringLiteral("-h") << QString::number(m_targetSize.height())
               << QStringLiteral("-r") << QString::number(m_fpsLimit)
               << QStringLiteral("--force-windows-fullscreen")
               << QStringLiteral("--keep-alive");
        if (!m_preferredGpuPciId.isEmpty()) {
            gsArgs << QStringLiteral("--prefer-vk-device") << m_preferredGpuPciId;
        }
        gsArgs << QStringLiteral("--")
               << QStringLiteral("/bin/sh") << QStringLiteral("-c") << shellScript;

        const QString stdbufPath = QStandardPaths::findExecutable(QStringLiteral("stdbuf"));
        if (!stdbufPath.isEmpty()) {
            QStringList wrappedArgs;
            wrappedArgs << QStringLiteral("-oL") << QStringLiteral("-eL") << m_env.gamescopePath << gsArgs;
            m_bridgeProcess->start(stdbufPath, wrappedArgs);
        } else {
            m_bridgeProcess->start(m_env.gamescopePath, gsArgs);
        }
        Q_EMIT statusMessage(QStringLiteral("Headless gamescope + PipeWire + Proton (%1) başlatılıyor...").arg(rt.name));
    } else {
        m_activeDisplay = qEnvironmentVariable("DISPLAY", QStringLiteral(":0"));
        m_bridgeProcess->start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), shellScript});
        Q_EMIT statusMessage(QStringLiteral("Proton Köprüsü (%1) başlatılıyor...").arg(m_activeDisplay));
    }

    if (!m_bridgeProcess->waitForStarted(5000)) {
        const QString err = QStringLiteral("Proton Köprüsü başlatılamadı: ") + m_bridgeProcess->errorString();
        m_canvas->setOverlayMessage(err);
        Q_EMIT errorOccurred(err);
        return false;
    }

    m_pollAttempts = 0;
    m_displayPollTimer->start(500);
    m_frameWatchdogTimer->start(45000);
    m_crashWatchTimer->start();
    if (m_muted || m_paused) {
        m_audioGuardTimer->start();
    }

    // Queue volume, playback speed, and any saved custom properties once started
    schedulePropertiesFlush();
    return true;
}

CapturedFrame ProtonBridgeBackend::latestFrameSnapshot() const {
    QMutexLocker lock(&m_snapshotMutex);
    return m_lastSnapshot;
}

void ProtonBridgeBackend::onFrameWatchdog() {
    if (m_stopping || m_visibleFrames > 0 || (m_paused && !m_frozenPids.isEmpty())) {
        return;
    }
    const QString diag = QStringLiteral(
        "Wallpaper Engine sahnesi 45 sn içinde görünür kare göndermedi (toplam kare: %1).\n"
        "Ayarlar > Performans & GPU bölümünden farklı GPU veya Proton sürümü deneyebilirsiniz.\n"
        "Detay: %2")
        .arg(m_receivedFrames)
        .arg(logFilePath());
    appendLog(QStringLiteral("[Wayloom] Watchdog: No visible frames after 45s (received=%1)").arg(m_receivedFrames), false);
    m_canvas->setOverlayMessage(diag);
    Q_EMIT statusMessage(QStringLiteral("Proton Köprüsü uyarısı: Görüntü alınamadı — Ayarlar > Loglar sekmesine bakın."));
}

void ProtonBridgeBackend::onCrashWatchTick() {
    if (m_stopping || !m_bridgeProcess) {
        return;
    }
    const QString newDump = findNewCrashDump();
    if (newDump.isEmpty()) {
        return;
    }
    m_mdmpSnapshot.insert(newDump);
    m_crashWatchTimer->stop();
    appendLog(QStringLiteral("[Wayloom] Detected wallpaper64.exe crash dump (%1) under %2!")
                  .arg(newDump, m_activeRuntime.name), false);

    // Stage 1 fallback: switch to a video-texture-safe Wine <= 10 runtime (ideally GE-Proton 10)
    if (m_fallbackStage < 1) {
        const ProtonRuntime safeRt = ProtonFinder::findBestVideoTextureSafeRuntime(m_env.protonRuntimes);
        if (!safeRt.protonScript.isEmpty() && safeRt.protonScript != m_activeRuntime.protonScript) {
            m_fallbackStage = 1;
            m_forcedRuntimeScript = safeRt.protonScript;
            m_disableWineDmo = false;
            appendLog(QStringLiteral("[Wayloom] Auto-recovering crash using compatible Proton: %1").arg(safeRt.name), false);
            m_canvas->setOverlayMessage(
                QStringLiteral("Wallpaper Engine çöktü — uyumlu %1 ile otomatik yeniden başlatılıyor...").arg(safeRt.name));
            Q_EMIT statusMessage(
                QStringLiteral("Sahne çöktü — %1 ile otomatik yeniden başlatılıyor...").arg(safeRt.name));
            QTimer::singleShot(0, this, [this]() {
                if (!m_stopping) {
                    launchWithCurrentStrategy(true);
                }
            });
            return;
        }
    }

    // Stage 2 fallback: disable Wine's experimental winedmo.dll to prevent 0xC0000005 crash
    if (m_fallbackStage < 2 && !m_disableWineDmo) {
        m_fallbackStage = 2;
        m_disableWineDmo = true;
        appendLog(QStringLiteral("[Wayloom] Auto-recovering crash using safe media mode (WINEDLLOVERRIDES=winedmo=d)"), false);
        m_canvas->setOverlayMessage(
            QStringLiteral("Wallpaper Engine çöktü — güvenli medya modu (winedmo=d) ile yeniden başlatılıyor...\n"
                           "Tam video dokuları için GE-Proton 10 kurmanız önerilir."));
        Q_EMIT statusMessage(QStringLiteral("Sahne çöktü — güvenli medya modu ile yeniden başlatılıyor..."));
        QTimer::singleShot(0, this, [this]() {
            if (!m_stopping) {
                launchWithCurrentStrategy();
            }
        });
        return;
    }

    // All fallbacks exhausted — stop the crashed white popup and report cleanly
    stopBridgeRuntimeOnly();
    const QString err = QStringLiteral(
        "Wallpaper Engine sahnesi beklenmedik şekilde çöktü (%1).\n"
        "Video dokulu sahneler için Ayarlar > Proton & Motor sekmesinden GE-Proton 10 seçmeniz önerilir.")
        .arg(newDump);
    m_canvas->setOverlayMessage(err);
    Q_EMIT errorOccurred(QStringLiteral("Wallpaper Engine sahnesi çöktü (%1)").arg(newDump));
}

void ProtonBridgeBackend::handleCapturedFrame(const CapturedFrame &frame) {
    // Allow startup frames through until Wallpaper Engine's real swapchain has painted
    // visible frames even if pause kicked in during boot; freeze happens right after.
    if ((m_paused && m_wallpaperSurfaceReady && m_visibleFrames >= 5) || !frame.valid()) {
        return;
    }

    if (!m_wallpaperSurfaceReady) {
        if (!m_useHeadlessGamescope || m_env.gamescopePath.isEmpty() ||
            (m_launchClock.isValid() && m_launchClock.elapsed() > 14000 && !findWallpaperProcessPids().isEmpty())) {
            m_wallpaperSurfaceReady = true;
        }
    }

    const uint8_t *px = reinterpret_cast<const uint8_t *>(frame.bgraData.constData());
    const int totalPixels = frame.width * frame.height;
    int sampled = 0;
    int nonBlack = 0;
    int nearWhite = 0;
    const int step = qMax(1, totalPixels / 2000);
    for (int i = 0; i < totalPixels; i += step) {
        ++sampled;
        const int o = i * 4;
        if (px[o] > 8 || px[o + 1] > 8 || px[o + 2] > 8) {
            ++nonBlack;
        }
        if (px[o] > 235 && px[o + 1] > 235 && px[o + 2] > 235) {
            ++nearWhite;
        }
    }
    const double pct = sampled > 0 ? (100.0 * nonBlack / sampled) : 0.0;
    const double whitePct = sampled > 0 ? (100.0 * nearWhite / sampled) : 0.0;

    // If Wallpaper Engine popped up its mostly-white crash dialog and produced a new .mdmp,
    // immediately trigger crash recovery instead of displaying/accepting the crash dialog.
    if (whitePct > 90.0 && !findNewCrashDump().isEmpty()) {
        onCrashWatchTick();
        return;
    }

    ++m_receivedFrames;
    if (m_receivedFrames == 1) {
        appendLog(QStringLiteral("[Wayloom] First frame captured: %1x%2 (non-black=%3%)")
                      .arg(frame.width).arg(frame.height).arg(pct, 0, 'f', 1), false);
    }

    // Ignore pre-launch Wine/Zenity/explorer splash frames before wallpaper64.exe creates its swapchain
    if (!m_wallpaperSurfaceReady) {
        return;
    }

    const bool isVisible = pct > 0.5;
    if (isVisible) {
        ++m_visibleFrames;
        if (m_visibleFrames == 1) {
            m_preserveCanvasOnRestart = false;
            m_frameWatchdogTimer->stop();
            appendLog(QStringLiteral("[Wayloom][%1] First visible Wallpaper Engine frame rendered! (%2x%3, non-black=%4%)")
                          .arg(m_screenName).arg(frame.width).arg(frame.height).arg(pct, 0, 'f', 1), false);
            Q_EMIT statusMessage(QStringLiteral("[%1] Proton Köprüsü aktif (%2x%3)")
                                     .arg(m_screenName).arg(frame.width).arg(frame.height));
        }
        // If fullscreen pause was requested during startup, wait until Wallpaper Engine has
        // presented several real frames so openWallpaper IPC finishes cleanly before SIGSTOP.
        if (m_visibleFrames >= 5 && m_paused && !m_deferredPauseScheduled && !m_stopping && m_bridgeProcess) {
            m_deferredPauseScheduled = true;
            QTimer::singleShot(1500, this, [this]() {
                if (m_paused && !m_stopping && m_bridgeProcess && m_frozenPids.isEmpty() &&
                    m_wallpaperSurfaceReady && m_visibleFrames >= 5) {
                    sendControlCommand({QStringLiteral("-control"), QStringLiteral("pause"),
                                        QStringLiteral("-location"), m_windowTitle});
                    sendControlCommand({QStringLiteral("-control"), QStringLiteral("pause")});
                    if (m_captureTimer && m_captureTimer->isActive()) {
                        m_captureTimer->stop();
                    }
                    m_freezeTimer->start();
                }
            });
        }
    }

    // Keep loading overlay visible until real Wallpaper Engine frames arrive
    const bool clearOverlay = (m_visibleFrames > 0);
    m_canvas->submitFrame(frame, clearOverlay);
    {
        QMutexLocker lock(&m_snapshotMutex);
        m_lastSnapshot = frame;
    }

    Q_EMIT frameUpdated(frame, clearOverlay);
    Q_EMIT frameCaptured(frame.width, frame.height, pct);
}

void ProtonBridgeBackend::onPipeWireFrame(const CapturedFrame &frame) {
    handleCapturedFrame(frame);
}

void ProtonBridgeBackend::onDetectDisplayTick() {
    if (m_pwCapturer.isRunning()) {
        m_displayPollTimer->stop();
        return;
    }

    ++m_pollAttempts;
    const bool usingGamescope = m_useHeadlessGamescope && !m_env.gamescopePath.isEmpty();

    if (usingGamescope && m_pipewireNodeId == 0) {
        const quint32 pwId = queryGamescopePipeWireNode();
        if (pwId > 0) {
            attachPipeWireNode(pwId);
            return;
        }
    }

    if (usingGamescope && m_activeDisplay.isEmpty()) {
        // Only trust our own bridge's stdout ("Starting Xwayland on :N") or our own
        // per-screen handshake file written by our child shellScript — never scan
        // /tmp/.X11-unix, which can belong to an external gamescope game.
        QFile f(m_displayHandshakeFile);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString d = QString::fromUtf8(f.readAll()).trimmed();
            if (d.startsWith(QLatin1Char(':'))) {
                m_activeDisplay = d;
            }
        }
    }

    // In headless gamescope mode, wait briefly for our own PipeWire node before falling
    // back to X11 capture on our verified Xwayland display.
    const bool allowX11Now = !usingGamescope || m_pollAttempts >= 10;
    if (allowX11Now && !m_activeDisplay.isEmpty()) {
        if (!m_x11Capturer.isConnected()) {
            m_x11Capturer.connectToDisplay(m_activeDisplay);
        }
        if (m_x11Capturer.isConnected()) {
            if (m_x11Capturer.acquireTargetWindow(m_windowTitle, usingGamescope)) {
                m_displayPollTimer->stop();
                const int intervalMs = qMax(4, 1000 / qBound(10, m_fpsLimit, 240));
                m_captureTimer->start(intervalMs);
                Q_EMIT statusMessage(QStringLiteral("Proton Köprüsü X11 yakalama aktif (%1 • %2 FPS)")
                                         .arg(m_activeDisplay)
                                         .arg(m_fpsLimit));
                return;
            }
        }
    }

    if (m_pollAttempts > 120) {
        m_displayPollTimer->stop();
        const QString tail = m_recentLogLines.isEmpty()
            ? QStringLiteral("Log boş.")
            : m_recentLogLines.mid(qMax(0, m_recentLogLines.size() - 5)).join(QLatin1Char('\n'));
        const QString err = QStringLiteral("Wallpaper Engine penceresi zaman aşımına uğradı.\n\nSon Log:\n%1").arg(tail);
        m_canvas->setOverlayMessage(err);
        Q_EMIT errorOccurred(QStringLiteral("Proton Köprüsü zaman aşımı — Ayarlar > Loglar sekmesini kontrol edin."));
    }
}

void ProtonBridgeBackend::onCaptureTick() {
    if (m_paused || m_pwCapturer.isRunning()) {
        return;
    }
    if (!m_x11Capturer.hasTargetWindow()) {
        const bool usingGamescope = m_useHeadlessGamescope && !m_env.gamescopePath.isEmpty();
        m_x11Capturer.acquireTargetWindow(m_windowTitle, usingGamescope);
        return;
    }
    if (m_x11Capturer.captureFrame(m_frameBuffer)) {
        handleCapturedFrame(m_frameBuffer);
    }
}

void ProtonBridgeBackend::queueBatLines(const QStringList &lines) {
    if (lines.isEmpty() || !m_bridgeProcess || m_stopping) {
        return;
    }
    QString existing;
    if (QFile::exists(m_cmdQueueFile)) {
        QFile prev(m_cmdQueueFile);
        if (prev.open(QIODevice::ReadOnly | QIODevice::Text)) {
            existing = QString::fromUtf8(prev.readAll());
        }
    }
    const QString tmpPath = m_cmdQueueFile + QStringLiteral(".tmp");
    QFile f(tmpPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QTextStream ts(&f);
        if (!existing.isEmpty()) {
            ts << existing;
            if (!existing.endsWith(QLatin1Char('\n'))) {
                ts << "\r\n";
            }
        }
        for (const QString &line : lines) {
            ts << line << "\r\n";
        }
        f.close();
        QFile::remove(m_cmdQueueFile);
        QFile::rename(tmpPath, m_cmdQueueFile);
    }
}

void ProtonBridgeBackend::sendControlCommand(const QStringList &weArgs) {
    if (m_env.wallpaperEngineExe.isEmpty() || !m_bridgeProcess || m_stopping) {
        return;
    }

    // Strict allowlist for in-container cmd.exe batch control commands to prevent
    // batch metacharacter injection (&, |, >, <, ^, !, %, quotes, newlines).
    static const QSet<QString> kAllowedActions = {
        QStringLiteral("play"),
        QStringLiteral("pause"),
        QStringLiteral("stop"),
        QStringLiteral("mute"),
        QStringLiteral("unmute")
    };
    static const QRegularExpression kSafeLocationRe(QStringLiteral("^[A-Za-z0-9_-]{1,64}$"));
    static const QRegularExpression kUnsafeExeRe(QStringLiteral(R"([\r\n"%&|<>^!])"));

    bool valid = false;
    if (weArgs.size() == 2 &&
        weArgs[0] == QLatin1String("-control") &&
        kAllowedActions.contains(weArgs[1])) {
        valid = true;
    } else if (weArgs.size() == 4 &&
               weArgs[0] == QLatin1String("-control") &&
               kAllowedActions.contains(weArgs[1]) &&
               weArgs[2] == QLatin1String("-location") &&
               kSafeLocationRe.match(weArgs[3]).hasMatch()) {
        valid = true;
    }

    const QString activeExe = m_activeWeExe.isEmpty() ? m_env.wallpaperEngineExe : m_activeWeExe;
    const QString weExeWin = ProtonFinder::toWinePath(activeExe);
    if (!valid || weExeWin.isEmpty() || kUnsafeExeRe.match(weExeWin).hasMatch()) {
        appendLog(QStringLiteral("[Wayloom] Rejected unsafe control command: %1")
                      .arg(weArgs.join(QLatin1Char(' '))), false);
        return;
    }

    QString cmdLine = QStringLiteral("\"%1\"").arg(weExeWin);
    for (const QString &arg : weArgs) {
        cmdLine += QLatin1Char(' ') + arg;
    }
    appendLog(QStringLiteral("[Wayloom] Queued in-container control command: %1").arg(weArgs.join(QLatin1Char(' '))), false);
    queueBatLines({cmdLine});
}

void ProtonBridgeBackend::stopBridgeRuntimeOnly() {
    m_captureTimer->stop();
    m_displayPollTimer->stop();
    m_frameWatchdogTimer->stop();
    m_crashWatchTimer->stop();
    m_freezeTimer->stop();
    m_audioGuardTimer->stop();
    m_fpsApplyTimer->stop();
    m_propsFlushTimer->stop();
    if (m_audioDumpProc) {
        m_audioDumpProc->disconnect(this);
        if (m_audioDumpProc->state() != QProcess::NotRunning) {
            m_audioDumpProc->kill();
            m_audioDumpProc->waitForFinished(200);
        }
        m_audioDumpProc->deleteLater();
        m_audioDumpProc = nullptr;
    }
    freezeWallpaperProcesses(false);
    m_pwCapturer.stop();
    m_x11Capturer.disconnect();
    m_inputBridge.disconnect();
    m_gamescopeWaylandDisplay.clear();
    QFile::remove(m_displayHandshakeFile);
    QFile::remove(m_cmdQueueFile);
    QFile::remove(m_propsTempFile);

    const bool hadBridge = (m_bridgeProcess != nullptr);
    if (m_bridgeProcess) {
        m_bridgeProcess->disconnect(this);
        const qint64 pid = m_bridgeProcess->processId();
        if (m_bridgeProcess->state() != QProcess::NotRunning) {
            if (pid > 0) {
                ::kill(-static_cast<pid_t>(pid), SIGCONT);
                ::kill(-static_cast<pid_t>(pid), SIGTERM);
            }
            m_bridgeProcess->terminate();
            if (!m_bridgeProcess->waitForFinished(1800)) {
                if (pid > 0) {
                    ::kill(-static_cast<pid_t>(pid), SIGKILL);
                }
                m_bridgeProcess->kill();
                m_bridgeProcess->waitForFinished(800);
            }
        }
        m_bridgeProcess->deleteLater();
        m_bridgeProcess = nullptr;
    }
    if (hadBridge && !m_activeCompatDir.isEmpty()) {
        cleanupIsolatedPrefix(m_env,
                              m_activeRuntime.protonScript.isEmpty() ? m_preferredProton : m_activeRuntime.protonScript,
                              m_activeCompatDir);
    }
    if (m_pipewireNodeId != 0) {
        QMutexLocker lock(&g_claimedPwNodesMutex);
        g_claimedPwNodes.remove(m_pipewireNodeId);
    }
    m_activeDisplay.clear();
    m_pipewireNodeId = 0;
}

void ProtonBridgeBackend::stop() {
    m_stopping = true;
    stopBridgeRuntimeOnly();
}

QVector<qint64> ProtonBridgeBackend::findWallpaperProcessPids() const {
    QVector<qint64> pids;
    if (m_activeCompatDir.isEmpty()) {
        return pids;
    }
    const QByteArray compatMarker = QByteArray("STEAM_COMPAT_DATA_PATH=") + m_activeCompatDir.toUtf8();
    const QByteArray pfxMarker = QByteArray("WINEPREFIX=") + m_activeCompatDir.toUtf8();
    QDir procDir(QStringLiteral("/proc"));
    const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 1) {
            continue;
        }
        QFile commFile(QStringLiteral("/proc/%1/comm").arg(pid));
        if (!commFile.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray comm = commFile.readAll().trimmed().toLower();
        // Only target Wallpaper Engine render processes (never wineserver, cmd.exe, or gamescope)
        if (!comm.startsWith("wallpaper64") &&
            !comm.startsWith("wallpaper32") &&
            !comm.startsWith("webwallpaper")) {
            continue;
        }
        QFile envFile(QStringLiteral("/proc/%1/environ").arg(pid));
        if (!envFile.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray raw = envFile.readAll();
        if (raw.contains(compatMarker) || raw.contains(pfxMarker)) {
            pids.append(pid);
        }
    }
    return pids;
}

void ProtonBridgeBackend::freezeWallpaperProcesses(bool freeze) {
    if (freeze) {
        const QVector<qint64> pids = findWallpaperProcessPids();
        for (qint64 pid : pids) {
            if (!m_frozenPids.contains(pid)) {
                if (::kill(static_cast<pid_t>(pid), SIGSTOP) == 0) {
                    m_frozenPids.append(pid);
                }
            }
        }
        if (!m_frozenPids.isEmpty()) {
            appendLog(QStringLiteral("[Wayloom] Froze %1 wallpaper process(es) (SIGSTOP) — 0% GPU & audio silenced")
                          .arg(m_frozenPids.size()), false);
        }
    } else {
        QSet<qint64> toWake;
        for (qint64 pid : m_frozenPids) {
            toWake.insert(pid);
        }
        for (qint64 pid : findWallpaperProcessPids()) {
            toWake.insert(pid);
        }
        const bool hadFrozen = !m_frozenPids.isEmpty();
        m_frozenPids.clear();
        for (qint64 pid : toWake) {
            ::kill(static_cast<pid_t>(pid), SIGCONT);
        }
        if (hadFrozen) {
            appendLog(QStringLiteral("[Wayloom] Resumed wallpaper process(es) (SIGCONT)"), false);
        }
    }
}

void ProtonBridgeBackend::setBridgeAudioStreamsMuted(bool mute) {
    m_audioMuteTarget = mute;
    if (m_stopping || m_activeCompatDir.isEmpty()) {
        return;
    }
    if (m_audioDumpProc && m_audioDumpProc->state() != QProcess::NotRunning) {
        m_audioMutePending = true;
        return;
    }
    const QVector<qint64> wePids = findWallpaperProcessPids();
    if (wePids.isEmpty()) {
        return;
    }
    QSet<QString> pidStrings;
    for (qint64 p : wePids) {
        pidStrings.insert(QString::number(p));
    }

    const QString pwDump = QStandardPaths::findExecutable(QStringLiteral("pw-dump"));
    const QString wpctl = QStandardPaths::findExecutable(QStringLiteral("wpctl"));
    if (!pwDump.isEmpty() && !wpctl.isEmpty()) {
        if (m_audioDumpProc) {
            m_audioDumpProc->deleteLater();
        }
        m_audioDumpProc = new QProcess(this);
        m_audioDumpProc->setProcessEnvironment(cleanHostEnvironment());
        connect(m_audioDumpProc, &QProcess::finished, this,
                [this, wpctl, pidStrings, mute](int exitCode, QProcess::ExitStatus) {
            if (!m_audioDumpProc) return;
            const QByteArray raw = m_audioDumpProc->readAllStandardOutput();
            m_audioDumpProc->deleteLater();
            m_audioDumpProc = nullptr;

            if (exitCode == 0 && !raw.isEmpty()) {
                const QJsonDocument doc = QJsonDocument::fromJson(raw);
                if (doc.isArray()) {
                    int touched = 0;
                    for (const QJsonValue &val : doc.array()) {
                        const QJsonObject obj = val.toObject();
                        if (obj.value(QStringLiteral("type")).toString() != QLatin1String("PipeWire:Interface:Node")) {
                            continue;
                        }
                        const QJsonObject props = obj.value(QStringLiteral("info")).toObject()
                                                      .value(QStringLiteral("props")).toObject();
                        const QString mediaClass = props.value(QStringLiteral("media.class")).toString();
                        if (!mediaClass.contains(QStringLiteral("Stream/Output/Audio"), Qt::CaseInsensitive)) {
                            continue;
                        }
                        const QString nodePid = props.value(QStringLiteral("application.process.id")).toVariant().toString();
                        if (!pidStrings.contains(nodePid)) {
                            continue;
                        }
                        const int nodeId = obj.value(QStringLiteral("id")).toInt(0);
                        if (nodeId > 0) {
                            QProcess wp;
                            wp.setProgram(wpctl);
                            wp.setArguments({QStringLiteral("set-mute"), QString::number(nodeId),
                                             mute ? QStringLiteral("1") : QStringLiteral("0")});
                            wp.setProcessEnvironment(cleanHostEnvironment());
                            wp.startDetached();
                            ++touched;
                        }
                    }
                    if (touched > 0) {
                        const int newState = mute ? 1 : 0;
                        if (m_lastMutedLogState != newState) {
                            m_lastMutedLogState = newState;
                            appendLog(QStringLiteral("[Wayloom][%1] PipeWire audio %2 on %3 stream(s)")
                                          .arg(m_screenName,
                                               mute ? QStringLiteral("muted") : QStringLiteral("unmuted"))
                                          .arg(touched), false);
                        }
                    }
                }
            }
            if (m_audioMutePending && !m_stopping) {
                m_audioMutePending = false;
                setBridgeAudioStreamsMuted(m_audioMuteTarget);
            }
        });
        m_audioDumpProc->start(pwDump, {});
        return;
    }

    // Fallback for PulseAudio-only setups without PipeWire/wpctl
    const QString pactl = QStandardPaths::findExecutable(QStringLiteral("pactl"));
    if (!pactl.isEmpty()) {
        if (m_audioDumpProc) {
            m_audioDumpProc->deleteLater();
        }
        m_audioDumpProc = new QProcess(this);
        m_audioDumpProc->setProcessEnvironment(cleanHostEnvironment());
        connect(m_audioDumpProc, &QProcess::finished, this,
                [this, pactl, pidStrings, mute](int exitCode, QProcess::ExitStatus) {
            if (!m_audioDumpProc) return;
            const QString text = QString::fromUtf8(m_audioDumpProc->readAllStandardOutput());
            m_audioDumpProc->deleteLater();
            m_audioDumpProc = nullptr;
            if (exitCode == 0) {
                static const QRegularExpression sinkRe(QStringLiteral(R"re(Sink Input #(\d+))re"));
                static const QRegularExpression pidRe(QStringLiteral(R"re(application\.process\.id\s*=\s*"(\d+)")re"));
                QString currentIdx;
                for (const QString &line : text.split(QLatin1Char('\n'))) {
                    const auto sm = sinkRe.match(line);
                    if (sm.hasMatch()) {
                        currentIdx = sm.captured(1);
                        continue;
                    }
                    const auto pm = pidRe.match(line);
                    if (pm.hasMatch() && !currentIdx.isEmpty() && pidStrings.contains(pm.captured(1))) {
                        QProcess pa;
                        pa.setProgram(pactl);
                        pa.setArguments({QStringLiteral("set-sink-input-mute"), currentIdx,
                                         mute ? QStringLiteral("1") : QStringLiteral("0")});
                        pa.setProcessEnvironment(cleanHostEnvironment());
                        pa.startDetached();
                        currentIdx.clear();
                    }
                }
            }
            if (m_audioMutePending && !m_stopping) {
                m_audioMutePending = false;
                setBridgeAudioStreamsMuted(m_audioMuteTarget);
            }
        });
        m_audioDumpProc->start(pactl, {QStringLiteral("list"), QStringLiteral("sink-inputs")});
    }
}

void ProtonBridgeBackend::onFreezeTimer() {
    if (m_paused && !m_stopping && m_bridgeProcess && m_wallpaperSurfaceReady && m_visibleFrames >= 5) {
        freezeWallpaperProcesses(true);
    }
}

void ProtonBridgeBackend::onAudioGuardTick() {
    if (m_stopping || !m_bridgeProcess) {
        m_audioGuardTimer->stop();
        return;
    }
    if (m_paused || m_muted) {
        setBridgeAudioStreamsMuted(true);
        if (m_paused && m_wallpaperSurfaceReady && m_visibleFrames >= 5 &&
            m_frozenPids.isEmpty() && !m_freezeTimer->isActive()) {
            freezeWallpaperProcesses(true);
        }
    } else {
        m_audioGuardTimer->stop();
    }
}

void ProtonBridgeBackend::setPaused(bool paused) {
    if (m_paused == paused) {
        return;
    }
    m_paused = paused;
    if (paused) {
        if (m_fpsApplyTimer && m_fpsApplyTimer->isActive()) {
            m_fpsApplyTimer->stop();
            if (m_fpsLimit != m_appliedFpsLimit || m_qualityPreset != m_appliedQualityPreset) {
                m_fpsDeferredWhilePaused = true;
            }
        }
        // 1) Silence all PipeWire/PulseAudio audio streams immediately (<10ms)
        setBridgeAudioStreamsMuted(true);
        m_audioGuardTimer->start();

        // If Wallpaper Engine hasn't created its swapchain and painted visible frames yet,
        // keep audio muted but let Proton/openWallpaper finish cleanly before pausing/SIGSTOP.
        if (!m_wallpaperSurfaceReady || m_visibleFrames < 5) {
            appendLog(QStringLiteral("[Wayloom][%1] Deferring pause/SIGSTOP until Wallpaper Engine renders (audio muted)")
                          .arg(m_screenName), false);
            return;
        }

        // 2) Send Wallpaper Engine pause commands (both -location for -playInWindow and global)
        if (m_bridgeProcess && !m_stopping && m_frozenPids.isEmpty()) {
            sendControlCommand({QStringLiteral("-control"), QStringLiteral("pause"),
                                QStringLiteral("-location"), m_windowTitle});
            sendControlCommand({QStringLiteral("-control"), QStringLiteral("pause")});
        }

        // 3) Stop X11 capture polling and freeze wallpaper64.exe after brief mute grace
        if (m_captureTimer && m_captureTimer->isActive()) {
            m_captureTimer->stop();
        }
        if (m_bridgeProcess && !m_stopping) {
            m_freezeTimer->start();
        }
    } else {
        // 1) Cancel pending freeze and wake wallpaper64.exe immediately
        m_freezeTimer->stop();
        freezeWallpaperProcesses(false);

        // 2) Resume Wallpaper Engine playback
        if (m_bridgeProcess && !m_stopping) {
            sendControlCommand({QStringLiteral("-control"), QStringLiteral("play"),
                                QStringLiteral("-location"), m_windowTitle});
            sendControlCommand({QStringLiteral("-control"), QStringLiteral("play")});
            if (m_propsDeferredWhileFrozen) {
                m_propsDeferredWhileFrozen = false;
                schedulePropertiesFlush();
            }
            if (m_fpsDeferredWhilePaused ||
                m_fpsLimit != m_appliedFpsLimit ||
                m_qualityPreset != m_appliedQualityPreset) {
                m_fpsDeferredWhilePaused = false;
                if (m_fpsLimit != m_appliedFpsLimit || m_qualityPreset != m_appliedQualityPreset) {
                    m_fpsApplyTimer->start();
                }
            }
        }

        // 3) Restore PipeWire audio mute state according to user's mute preference
        if (!m_muted) {
            m_audioGuardTimer->stop();
        }
        QTimer::singleShot(80, this, [this]() {
            if (!m_stopping && !m_paused) {
                setBridgeAudioStreamsMuted(m_muted);
            }
        });

        if (m_captureTimer && !m_captureTimer->isActive() && m_x11Capturer.isConnected()) {
            m_captureTimer->start(qMax(4, 1000 / m_fpsLimit));
        }
    }
}

void ProtonBridgeBackend::setVolume(int volume) {
    m_volume = qBound(0, volume, 100);
    m_flatProps.insert(QStringLiteral("volume"), m_volume);
    schedulePropertiesFlush();
}

void ProtonBridgeBackend::setMuted(bool muted) {
    m_muted = muted;
    setBridgeAudioStreamsMuted(m_paused || m_muted);
    if (m_paused || m_muted) {
        m_audioGuardTimer->start();
    } else {
        m_audioGuardTimer->stop();
    }
    if (m_bridgeProcess && !m_stopping && m_frozenPids.isEmpty()) {
        sendControlCommand({QStringLiteral("-control"),
                            muted ? QStringLiteral("mute") : QStringLiteral("unmute")});
    }
}

void ProtonBridgeBackend::setScaleMode(ScaleMode mode) {
    if (m_canvas) {
        m_canvas->setScaleMode(mode);
    }
}

void ProtonBridgeBackend::onFpsApplyTimer() {
    const bool fpsChanged = (m_fpsLimit != m_appliedFpsLimit);
    const bool qualityChanged = (m_qualityPreset != m_appliedQualityPreset);
    if (m_stopping || !m_bridgeProcess || (!fpsChanged && !qualityChanged)) {
        return;
    }
    if (m_paused) {
        m_fpsDeferredWhilePaused = true;
        return;
    }
    if (fpsChanged && qualityChanged) {
        appendLog(QStringLiteral("[Wayloom][%1] Applying per-screen FPS (%2 -> %3) and quality (%4 -> %5)")
                      .arg(m_screenName).arg(m_appliedFpsLimit).arg(m_fpsLimit)
                      .arg(m_appliedQualityPreset, m_qualityPreset), false);
    } else if (qualityChanged) {
        appendLog(QStringLiteral("[Wayloom][%1] Applying scene quality preset: %2 -> %3")
                      .arg(m_screenName, m_appliedQualityPreset, m_qualityPreset), false);
    } else {
        appendLog(QStringLiteral("[Wayloom][%1] Applying per-screen FPS limit: %2 -> %3 FPS")
                      .arg(m_screenName).arg(m_appliedFpsLimit).arg(m_fpsLimit), false);
    }
    launchWithCurrentStrategy(true, true);
}

void ProtonBridgeBackend::setFpsLimit(int fps) {
    const int clamped = qBound(10, fps, 240);
    if (m_fpsLimit == clamped) {
        return;
    }
    m_fpsLimit = clamped;
    if (m_captureTimer->isActive()) {
        m_captureTimer->setInterval(qMax(4, 1000 / m_fpsLimit));
    }
    if (!m_bridgeProcess || m_stopping) {
        return;
    }
    const bool pendingDiff = (m_fpsLimit != m_appliedFpsLimit) || (m_qualityPreset != m_appliedQualityPreset);
    if (m_paused) {
        m_fpsDeferredWhilePaused = pendingDiff;
        return;
    }
    if (pendingDiff) {
        m_fpsApplyTimer->start();
    } else {
        m_fpsApplyTimer->stop();
    }
}

void ProtonBridgeBackend::setQualityPreset(const QString &preset) {
    const QString normalized = normalizeSceneQuality(preset);
    if (m_qualityPreset == normalized) {
        return;
    }
    m_qualityPreset = normalized;
    if (!m_bridgeProcess || m_stopping) {
        return;
    }
    const bool pendingDiff = (m_fpsLimit != m_appliedFpsLimit) || (m_qualityPreset != m_appliedQualityPreset);
    if (m_paused) {
        m_fpsDeferredWhilePaused = pendingDiff;
        return;
    }
    if (pendingDiff) {
        m_fpsApplyTimer->start();
    } else {
        m_fpsApplyTimer->stop();
    }
}

void ProtonBridgeBackend::setPlaybackSpeed(double speed) {
    m_playbackSpeed = qBound(0.1, speed, 5.0);
    m_flatProps.insert(QStringLiteral("rate"), qRound(m_playbackSpeed * 100.0));
    schedulePropertiesFlush();
}

void ProtonBridgeBackend::setFlipHorizontal(bool flip) {
    if (m_canvas) {
        m_canvas->setFlipHorizontal(flip);
    }
}

void ProtonBridgeBackend::setInteractive(bool interactive) {
    if (m_canvas) {
        m_canvas->setMouseTracking(interactive);
        m_canvas->setFocusPolicy(interactive ? Qt::StrongFocus : Qt::NoFocus);
    }
}

void ProtonBridgeBackend::setUvCrop(const QRectF &crop) {
    if (m_canvas) {
        m_canvas->setUvCrop(crop);
    }
}

void ProtonBridgeBackend::injectTestClickNormalized(double nx, double ny) {
    m_inputBridge.sendPointerMoveNormalized(nx, ny);
    m_inputBridge.sendMouseButton(0x110, true);
    m_inputBridge.sendMouseButton(0x110, false);
}

QJsonObject ProtonBridgeBackend::flattenPropertiesForCli(const QJsonObject &props) {
    QJsonObject flat;
    for (auto it = props.begin(); it != props.end(); ++it) {
        if (it.value().isObject()) {
            const QJsonObject obj = it.value().toObject();
            if (obj.contains(QStringLiteral("value"))) {
                flat.insert(it.key(), obj.value(QStringLiteral("value")));
                continue;
            }
        }
        flat.insert(it.key(), it.value());
    }
    return flat;
}

void ProtonBridgeBackend::schedulePropertiesFlush() {
    if (!m_bridgeProcess || m_stopping || m_flatProps.isEmpty()) {
        return;
    }
    m_propsFlushTimer->start();
}

void ProtonBridgeBackend::flushPendingProperties() {
    if (!m_bridgeProcess || m_stopping || m_flatProps.isEmpty()) {
        return;
    }
    if (!m_frozenPids.isEmpty()) {
        m_propsDeferredWhileFrozen = true;
        return;
    }
    // Official Wallpaper Engine CLI requires FLAT JSON wrapped in RAW~(...)~END
    // and -location "<windowTitle>" when targeting a -playInWindow instance.
    // Sanitize against RAW~ boundary breakout, newlines, and batch '!' expansion before writing props file.
    QString compactJson = QString::fromUtf8(QJsonDocument(m_flatProps).toJson(QJsonDocument::Compact));
    compactJson.remove(QLatin1Char('\r')).remove(QLatin1Char('\n'));
    compactJson.replace(QStringLiteral(")~END"), QStringLiteral(")\\u007eEND"));
    compactJson.replace(QLatin1Char('!'), QStringLiteral("\\u0021"));
    const QString rawPayload = QStringLiteral("RAW~(%1)~END").arg(compactJson);
    {
        QFile pf(m_propsTempFile);
        if (!pf.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            return;
        }
        pf.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        pf.write(rawPayload.toUtf8());
        pf.write("\r\n");
    }

    static const QRegularExpression kUnsafeBatPathRe(QStringLiteral(R"([\r\n"%&|<>^!])"));
    const QString activeExe = m_activeWeExe.isEmpty() ? m_env.wallpaperEngineExe : m_activeWeExe;
    const QString weExeWin = ProtonFinder::toWinePath(activeExe);
    const QString propsWinPath = ProtonFinder::toWinePath(m_propsTempFile);
    if (weExeWin.isEmpty() || propsWinPath.isEmpty() ||
        kUnsafeBatPathRe.match(weExeWin).hasMatch() ||
        kUnsafeBatPathRe.match(propsWinPath).hasMatch()) {
        appendLog(QStringLiteral("[Wayloom] Rejected unsafe path in flushPendingProperties"), false);
        return;
    }
    appendLog(QStringLiteral("[Wayloom] Queued applyProperties (%1): %2").arg(m_windowTitle, rawPayload), false);
    queueBatLines({
        QStringLiteral("for /f \"usebackq delims=\" %%A in (\"%1\") do echo [Wayloom-BAT] Applying: %%A").arg(propsWinPath),
        QStringLiteral("for /f \"usebackq delims=\" %%A in (\"%1\") do \"%2\" -control applyProperties -location \"%3\" -properties %%A").arg(propsWinPath, weExeWin, m_windowTitle),
        QStringLiteral("for /f \"usebackq delims=\" %%A in (\"%1\") do \"%2\" -control applyProperties -properties %%A").arg(propsWinPath, weExeWin),
    });
}

void ProtonBridgeBackend::applyCustomProperties(const QJsonObject &props) {
    if (props.isEmpty()) {
        return;
    }
    const QJsonObject flat = flattenPropertiesForCli(props);
    for (auto it = flat.begin(); it != flat.end(); ++it) {
        m_flatProps.insert(it.key(), it.value());
    }
    schedulePropertiesFlush();
}

} // namespace wayloom
