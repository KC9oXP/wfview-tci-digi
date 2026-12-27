#pragma once

// Audio waterfall, 0..3 kHz, newest line at the top, with a frequency scale
// and the modem's carrier marker. Click to tune (emits clicked), mouse wheel
// nudges 1 Hz (emits nudged), hover shows the frequency.
//
// History: the last kHistRows lines are kept. Shift+wheel (or PgUp/PgDn)
// scrolls back in time; clicking still tunes. Esc, End or right-click > Live
// returns to the newest line.

#include <QImage>
#include <QStringList>
#include <QVector>
#include <QWidget>

class WaterfallWidget : public QWidget
{
    Q_OBJECT

public:
    explicit WaterfallWidget(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    double minHz() const
    {
        return m_minHz;
    }
    double maxHz() const
    {
        return m_maxHz;
    }

public slots:
    void addLine(const QVector<float> &db, double hzPerBin);
    // Carrier and the signal width drawn around it.
    void setMarker(double hz, double bandwidthHz);
    // Thin labelled lines at these frequencies (e.g. SSTV 1200/1500/1900/2300 Hz).
    void setGuides(const QVector<double> &hz, const QStringList &labels = QStringList());
    void setTransmitting(bool on);
    // Frequency range shown (default 0..3000 Hz).
    void setRange(double minHz, double maxHz);
    // A second marker in red: the transmit frequency and width (FT8/FT4); width 0 = none.
    void setTxMarker(double hz, double bandwidthHz);
    // Side-by-side bins of this width from firstHz up, each with a dot in the middle: a click on a dot
    // emits binClicked with the bin's middle. Width 0 = none (FT8/FT4: best packing of signals).
    void setBins(double firstHz, double widthHz, double lastHz);
    // Right-click emits rightClicked (the FT tab: Tx frequency); Ctrl+right-click then opens the menu.
    void setRightClickTunes(bool on)
    {
        m_rightTunes = on;
    }
    void clearImage();
    void goLive();

public:
    static constexpr int kHistRows = 2000;
    // Middle of the bin whose dot is at this point of the widget; < 0: none.
    double binDotAt(const QPointF &pos) const;
    // Where that dot is drawn, for bin 0, 1, ... (for tests).
    QPointF binDot(int index) const;
    int binCount() const;
    int historyOffset() const
    {
        return m_offset;
    }

signals:
    void clicked(double hz);
    void binClicked(double centreHz);
    void rightClicked(double hz); // only with setRightClickTunes(true)
    void nudged(double hz);
    void saveRequested(); // context menu: save a picture

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    int scaleHeight() const;
    double xToHz(double x) const;
    double hzToX(double hz) const;
    QRgb colour(double v) const; // v 0..1
    int visibleRows() const;
    void scrollBy(int rows);

    QImage m_img; // ring of kHistRows lines; m_head is the newest
    int m_head = 0;
    int m_count = 0;
    int m_offset = 0; // lines scrolled back from the newest
    QVector<qint64> m_times; // ms since epoch of each line
    double m_minHz = 0.0;
    double m_maxHz = 3000.0;
    double m_marker = 1000.0;
    double m_bw = 31.25;
    QVector<double> m_guides;
    QStringList m_guideLabels;
    bool m_tx = false;
    bool m_rightTunes = false;
    double m_txMarker = 0.0;
    double m_txBw = 0.0;
    double m_binFirst = 0.0, m_binWidth = 0.0, m_binLast = 0.0;
    bool m_binPressed = false; // the button went down on a dot: dragging does not tune
    double m_floor = -100.0; // slowly tracked noise floor, dB
    bool m_floorSet = false;
    int m_hoverX = -1;
    QPointF m_hoverPos;
    QVector<QRgb> m_palette;
};
