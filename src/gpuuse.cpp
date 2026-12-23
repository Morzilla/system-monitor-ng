/*
    SPDX-FileCopyrightText: 2026 Morzilla
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "gpuuse.h"

#include <QFile>

#include <algorithm>

#include <dirent.h>
#include <unistd.h>

namespace
{
// (plain calls: a browser has hundreds of open files)
QList<QByteArray> devicesOf(qint64 pid)
{
    QList<QByteArray> found;
    const QByteArray folder = "/proc/" + QByteArray::number(pid);
    const QByteArray open = folder + "/fd";
    DIR *files = opendir(open.constData());
    if (!files) {
        return found;
    }
    while (const dirent *file = readdir(files)) {
        char target[32];
        const ssize_t length = readlinkat(dirfd(files), file->d_name, target, sizeof(target));
        if (length > 0 && QByteArrayView(target, length).startsWith("/dev/dri/")) {
            found.append(QByteArray(folder + "/fdinfo/" + file->d_name));
        }
    }
    closedir(files);
    return found;
}
}

std::optional<GpuClient> GpuUse::parse(const QByteArray &fdinfo)
{
    GpuClient client;
    QByteArray device;
    QByteArray number;
    QHash<QByteArray, double> capacity;
    const auto lines = fdinfo.split('\n');
    for (const QByteArray &line : lines) {
        const auto colon = line.indexOf(':');
        if (colon < 0 || !line.startsWith("drm-")) {
            continue;
        }
        const QByteArray key = line.left(colon);
        const QByteArray value = line.mid(colon + 1).trimmed();
        const double figure = value.split(' ').constFirst().toDouble();
        if (key == "drm-pdev") {
            device = value;
        } else if (key == "drm-client-id") {
            number = value;
        } else if (key.startsWith("drm-engine-capacity-")) {
            capacity[key.mid(20)] = figure;
        } else if (key.startsWith("drm-engine-")) {
            client.engines[key.mid(11)].busy = figure;
        } else if (key.startsWith("drm-cycles-")) {
            client.engines[key.mid(11)].busy = figure;
        } else if (key.startsWith("drm-total-cycles-")) {
            client.engines[key.mid(17)].total = figure;
        }
    }
    if (number.isEmpty() || client.engines.isEmpty()) {
        return std::nullopt;
    }
    for (auto it = capacity.cbegin(); it != capacity.cend(); ++it) {
        if (const auto engine = client.engines.find(it.key()); engine != client.engines.end() && *it > 1) {
            engine->busy /= *it;
        }
    }
    client.id = device + '/' + number;
    return client;
}

QHash<QByteArray, double> GpuUse::shares(const QHash<QByteArray, GpuClient> &before, const QHash<QByteArray, GpuClient> &now, double nanoseconds)
{
    QHash<QByteArray, double> engines; // of all its clients
    for (const GpuClient &client : now) {
        const auto old = before.constFind(client.id);
        if (old == before.constEnd()) {
            continue;
        }
        // (two cards have engines of the same names)
        const QByteArray device = client.id.left(client.id.lastIndexOf('/') + 1);
        for (auto it = client.engines.cbegin(); it != client.engines.cend(); ++it) {
            const auto was = old->engines.value(it.key());
            const double time = it->total > 0 ? it->total - was.total : nanoseconds;
            if (time > 0) {
                engines[device + it.key()] += std::max(0.0, it->busy - was.busy) / time * 100;
            }
        }
    }
    for (double &one : engines) {
        one = std::min(100.0, one);
    }
    return engines;
}

void GpuUse::begin()
{
    if (!m_clock.isValid()) {
        m_clock.start();
    }
    for (Holder &holder : m_holders) {
        holder.seen = false;
    }
}

QHash<QByteArray, double> GpuUse::read(qint64 pid, qint64 startTime, bool search)
{
    auto it = m_holders.find(pid);
    if (it != m_holders.end() && it->startTime != startTime) {
        m_holders.erase(it);
        it = m_holders.end();
    }
    if (search) {
        const auto files = devicesOf(pid);
        if (files.isEmpty()) {
            if (it != m_holders.end()) {
                m_holders.erase(it);
            }
            return {};
        }
        if (it == m_holders.end()) {
            it = m_holders.insert(pid, Holder());
            it->startTime = startTime;
        }
        it->files = files;
    }
    if (it == m_holders.end()) {
        return {};
    }
    it->seen = true;
    QHash<QByteArray, GpuClient> clients;
    for (const QByteArray &name : std::as_const(it->files)) {
        QFile file(QString::fromLatin1(name));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        if (const auto client = parse(file.readAll())) {
            clients.insert(client->id, *client);
            m_known = true;
        }
    }
    const double now = double(m_clock.nsecsElapsed());
    const auto used = it->at > 0 ? shares(it->clients, clients, now - it->at) : QHash<QByteArray, double>();
    it->clients = clients;
    it->at = now;
    return used;
}

void GpuUse::end()
{
    m_holders.removeIf([](const auto &item) {
        return !item.value().seen;
    });
}
