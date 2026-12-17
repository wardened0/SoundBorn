#pragma once
#include <QAbstractListModel>
#include <QVariantList>

class TrackModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QVariantList source READ source WRITE setSource NOTIFY sourceChanged)
    QVariantList items;
    static QString id(const QVariant &item) { return item.toMap().value("id").toString(); }

  public:
    QVariantList source() const { return items; }
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(items.size()); }
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "trackData"}}; }
    QVariant data(const QModelIndex &idx, int role) const override {
        return role == Qt::UserRole && idx.isValid() ? items.value(idx.row()) : QVariant{};
    }
    void setSource(const QVariantList &next) {
        if (items == next)
            return;
        // Keep shared rows alive when inserting a page, liking or deleting a track.
        int prefix = 0, oldEnd = int(items.size()), newEnd = int(next.size());
        while (prefix < oldEnd && prefix < newEnd && id(items[prefix]) == id(next[prefix]))
            ++prefix;
        while (oldEnd > prefix && newEnd > prefix && id(items[oldEnd - 1]) == id(next[newEnd - 1])) {
            --oldEnd;
            --newEnd;
        }
        if (oldEnd > newEnd) {
            beginRemoveRows({}, newEnd, oldEnd - 1);
            items.remove(newEnd, oldEnd - newEnd);
            endRemoveRows();
        } else if (oldEnd < newEnd) {
            beginInsertRows({}, oldEnd, newEnd - 1);
            items = items.mid(0, oldEnd) + next.mid(oldEnd, newEnd - oldEnd) + items.mid(oldEnd);
            endInsertRows();
        }
        int first = -1;
        for (int i = 0; i <= next.size(); ++i) {
            if (i < next.size() && items[i] != next[i]) {
                if (first < 0)
                    first = i;
                items[i] = next[i];
            } else if (first >= 0) {
                emit dataChanged(index(first), index(i - 1), {Qt::UserRole});
                first = -1;
            }
        }
        emit sourceChanged();
    }
  signals:
    void sourceChanged();
};
