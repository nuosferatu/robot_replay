#include "app/log_list_model.h"

#include <algorithm>
#include <cmath>

namespace robot_replay {

LogListModel::LogListModel(const TimelineStore& store, QObject* parent)
    : QAbstractListModel(parent), store_(store) {}

int LogListModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return row_count_;
}

QVariant LogListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const int row = index.row();
    if (row < 0 || row >= row_count_) {
        return {};
    }

    if (role == IsCurrentRole) {
        return (active_first_ >= 0 && row >= active_first_ && row <= active_last_);
    }

    if (!EnsureRowCached(row)) {
        switch (role) {
            case TsMsRole:
                return 0.0;
            case TagRole:
            case ContentRole:
                return QString();
            default:
                return {};
        }
    }

    switch (role) {
        case TsMsRole:
            return cached_ts_ms_;
        case TagRole:
            return cached_tag_;
        case ContentRole:
            return cached_content_;
        default:
            return {};
    }
}

QHash<int, QByteArray> LogListModel::roleNames() const {
    static const QHash<int, QByteArray> kRoles = {
        {TsMsRole, QByteArrayLiteral("tsMs")},
        {TagRole, QByteArrayLiteral("tag")},
        {ContentRole, QByteArrayLiteral("content")},
        {IsCurrentRole, QByteArrayLiteral("isCurrent")},
    };
    return kRoles;
}

void LogListModel::InvalidateRowCache() const {
    cached_row_ = -1;
}

bool LogListModel::EnsureRowCached(int row) const {
    if (cached_row_ == row) {
        return true;
    }
    LogRowView view;
    if (!store_.ReadLogRowAt(topic_, tag_filter_, static_cast<size_t>(row), view)) {
        cached_row_ = -1;
        return false;
    }
    cached_row_ = row;
    cached_ts_ms_ = static_cast<double>(view.ts_ms);
    cached_tag_ = QString::fromStdString(view.tag);
    cached_content_ = QString::fromStdString(view.content);
    return true;
}

void LogListModel::ResetEmpty() {
    if (row_count_ == 0 && active_first_ < 0 && active_last_ < 0 && topic_.empty()) {
        return;
    }
    const int old_count = row_count_;
    const int old_first = active_first_;
    const int old_last = active_last_;

    beginResetModel();
    InvalidateRowCache();
    topic_.clear();
    tag_filter_ = "All";
    store_generation_ = 0;
    bucket_structure_rev_ = 0;
    row_count_ = 0;
    prev_active_first_ = -1;
    active_first_ = -1;
    active_last_ = -1;
    endResetModel();

    if (old_count != 0) {
        emit countChanged();
    }
    const bool active_changed = (old_first != active_first_ || old_last != active_last_);
    if (active_changed) {
        emit activeRangeChanged();
    }
    emit synced(true, active_changed);
}

void LogListModel::Sync(const PlaybackState& pb,
                        const WorldSnapshot& snap,
                        const LogViewRendererConfig& log_cfg) {
    const std::string next_topic = log_cfg.topic;
    const std::string next_tag = log_cfg.tag_filter.empty() ? "All" : log_cfg.tag_filter;
    const bool active = pb.has_data && log_cfg.enabled && !next_topic.empty() &&
                        (pb.max_viewed_ts_ms > 0 || pb.current_ts_ms > 0);

    if (!active) {
        if (row_count_ > 0 || active_first_ >= 0 || active_last_ >= 0) {
            const int old_count = row_count_;
            const int old_first = active_first_;
            const int old_last = active_last_;
            beginResetModel();
            InvalidateRowCache();
            topic_ = next_topic;
            tag_filter_ = next_tag;
            store_generation_ = 0;
            bucket_structure_rev_ = 0;
            row_count_ = 0;
            prev_active_first_ = -1;
            active_first_ = -1;
            active_last_ = -1;
            endResetModel();
            if (old_count != 0) {
                emit countChanged();
            }
            const bool active_changed = (old_first != active_first_ || old_last != active_last_);
            if (active_changed) {
                emit activeRangeChanged();
            }
            emit synced(true, active_changed);
        } else {
            topic_ = next_topic;
            tag_filter_ = next_tag;
            store_generation_ = 0;
            bucket_structure_rev_ = 0;
        }
        return;
    }

    bool has_matched_slice = false;
    int64_t matched_slice_ts = 0;
    if (snap.valid) {
        const TopicSlice* slice = snap.FindTopic(DataType::TextLog, next_topic);
        if (slice != nullptr && !slice->expired_by_decay && !slice->records_at_ts.empty()) {
            has_matched_slice = true;
            matched_slice_ts = slice->matched_ts_ms;
        }
    }

    const int64_t upper_ts = std::max(pb.current_ts_ms, pb.max_viewed_ts_ms);
    const LogWindowMeta meta = store_.QueryLogWindowMeta(
        next_topic, upper_ts, next_tag, has_matched_slice, matched_slice_ts
    );
    const int next_count = static_cast<int>(meta.count);

    const bool need_reset = (topic_ != next_topic) ||
                            (tag_filter_ != next_tag) ||
                            (store_generation_ != meta.store_generation) ||
                            (bucket_structure_rev_ != meta.bucket_structure_rev) ||
                            (next_count < row_count_);

    const int old_count = row_count_;
    const int old_first = active_first_;
    const int old_last = active_last_;

    if (need_reset) {
        if (old_count == 0 && next_count == 0) {
            topic_ = next_topic;
            tag_filter_ = next_tag;
            store_generation_ = meta.store_generation;
            bucket_structure_rev_ = meta.bucket_structure_rev;
            return;
        }

        beginResetModel();
        InvalidateRowCache();
        topic_ = next_topic;
        tag_filter_ = next_tag;
        store_generation_ = meta.store_generation;
        bucket_structure_rev_ = meta.bucket_structure_rev;
        row_count_ = next_count;
        prev_active_first_ = -1;
        active_first_ = meta.active_first;
        active_last_ = meta.active_last;
        endResetModel();

        if (old_count != row_count_) {
            emit countChanged();
        }
        const bool active_changed = (old_first != active_first_ || old_last != active_last_);
        if (active_changed) {
            emit activeRangeChanged();
        }
        emit synced(true, active_changed);
        return;
    }

    const bool active_changed = (old_first != meta.active_first || old_last != meta.active_last);
    const bool count_changed = (next_count != old_count);
    if (!active_changed && !count_changed) {
        return;
    }

    if (active_changed) {
        prev_active_first_ = old_first;
        active_first_ = meta.active_first;
        active_last_ = meta.active_last;
    }

    if (count_changed) {
        beginInsertRows(QModelIndex(), old_count, next_count - 1);
        row_count_ = next_count;
        endInsertRows();
    }

    if (active_changed && old_count > 0) {
        static const QVector<int> kIsCurrentRoles = {IsCurrentRole};
        if (old_first >= 0 && old_first < old_count) {
            const int clamped_last = std::min(old_last, old_count - 1);
            emit dataChanged(index(old_first, 0), index(clamped_last, 0), kIsCurrentRoles);
        }
        if (active_first_ >= 0 && active_first_ < old_count) {
            const int clamped_last = std::min(active_last_, old_count - 1);
            emit dataChanged(index(active_first_, 0), index(clamped_last, 0), kIsCurrentRoles);
        }
    }

    if (count_changed) {
        emit countChanged();
    }
    if (active_changed) {
        emit activeRangeChanged();
    }
    emit synced(false, active_changed);
}

int LogListModel::findLastIndexAtOrBefore(double ts_ms) const {
    if (row_count_ <= 0 || topic_.empty() || !std::isfinite(ts_ms)) {
        return -1;
    }
    const int64_t query_ts = static_cast<int64_t>(std::llround(ts_ms));
    return store_.FindLastLogIndexAtOrBefore(
        topic_, tag_filter_, query_ts, static_cast<size_t>(row_count_)
    );
}

}  // namespace robot_replay
