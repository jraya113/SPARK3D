#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QNetworkRequest>
#include <QString>
#include <QUrl>

#include <string>

namespace spark3d::services::cloud {

/// Credentials may travel over TLS, or in clear text to this computer only (for example a
/// local MinIO). Returns an empty string when allowed, otherwise the reason.
[[nodiscard]] inline std::string CheckCredentialTransport(const QUrl& url) {
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("https") || scheme == QLatin1String("wss")) {
        return {};
    }
    const QString host = url.host().toLower();
    if (host == QLatin1String("localhost") || QHostAddress(host).isLoopback()) {
        return {};
    }
    return "Refusing to send credentials to " + host.toStdString() + " without https";
}

/// Fails a transfer that makes no progress for `timeoutMs`. Requests that carry credentials
/// only follow redirects within the same origin, so another server never receives them.
inline void ApplyRequestPolicy(QNetworkRequest& request, int timeoutMs, bool hasCredentials) {
    request.setTransferTimeout(timeoutMs);
    if (hasCredentials) {
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::SameOriginRedirectPolicy);
    }
}

/// Percent-encodes one URL path segment, including any slash in it.
[[nodiscard]] inline std::string EncodeSegment(const std::string& segment) {
    return QByteArray::fromStdString(segment).toPercentEncoding().toStdString();
}

} // namespace spark3d::services::cloud
