// What a cut consists of: a stretch of real time in pieces, each showing one camera or all of them,
// or left out. Times are ms since the epoch. Nothing here touches the footage.
#pragma once
#include <QJsonObject>
#include <QList>
#include <optional>

class Edit
{
public:
    static constexpr int All = -1; // side by side
    static constexpr qint64 Shortest = 100;
    struct Piece {
        qint64 from = 0, to = 0;
        int channel = All;
        bool removed = false;
        bool operator==(const Piece &) const = default;
    };
    struct Range {
        qint64 from = 0, to = 0;
        bool operator==(const Range &) const = default;
    };
    struct State {
        QList<Piece> pieces;
        QList<int> muted;
        bool operator==(const State &) const = default;
    };

    Edit() = default;
    // footage: what can be used at most. The cut begins as from..to in one piece.
    Edit(Range footage, Range cut, int channel);

    const QList<Piece> &pieces() const { return m_now.pieces; }
    Range footage() const { return m_footage; }
    bool isMuted(int channel) const { return m_now.muted.contains(channel); }
    int pieceAt(qint64 t) const; // -1 outside the cut
    qint64 length() const;       // of what is kept
    QList<Range> kept() const;   // neighbours joined
    // t itself if it is kept, otherwise where the next kept piece begins.
    std::optional<qint64> nextKept(qint64 t) const;

    // Each returns whether it changed anything, and is one step to undo.
    bool split(qint64 t);
    bool setRemoved(int piece, bool on); // the last kept piece stays
    bool show(int piece, int channel);
    bool setMuted(int channel, bool on);
    // Edge 0 begins the cut, edge n ends it, the others lie between pieces. A drag is many moves
    // and one step to undo: call with `last` when it ends.
    bool moveEdge(int edge, qint64 t, bool last = true);

    // The cut starts or ends here, whatever pieces that leaves out.
    bool begin(qint64 t);
    bool end(qint64 t);

    bool canUndo() const { return !m_before.isEmpty(); }
    bool canRedo() const { return !m_after.isEmpty(); }
    void undo();
    void redo();
    bool changed() const { return canUndo(); }

    QJsonObject toJson() const;
    static std::optional<Edit> fromJson(const QJsonObject &o);

private:
    bool become(const State &s);
    Range m_footage;
    State m_now;
    std::optional<State> m_dragFrom;
    QList<State> m_before, m_after;
};
