#ifndef MULTIZIMBUTTON_H
#define MULTIZIMBUTTON_H

#include <QToolButton>

class QListWidget;
class QButtonGroup;
class QListWidgetItem;
class QRadioButton;
class QLabel;

class ZimItemWidget : public QWidget {
    Q_OBJECT

public:
    ZimItemWidget(QString text, QIcon icon, QWidget *parent = nullptr);

    QRadioButton* getRadioButton() const { return radioBt; }

private:
    QLabel* textLabel;
    QLabel* iconLabel;
    QRadioButton* radioBt;
};

class MultiZimButton : public QToolButton {
    Q_OBJECT

public:
    explicit MultiZimButton(QWidget *parent = nullptr);

signals:
    void selectedZimChanged();

public slots:
    void updateDisplay();
    void onBooksChanged();
    void onCurrentZimChanged();
    QStringList getZimIds() const;

private:
    QListWidget* mp_buttonList;
    QButtonGroup* mp_radioButtonGroup;
    QString m_currentZimId;
    QString m_selectedZimId;

    bool isBookAvailable(const QString& bookId) const;
    void setSelectedZimId(const QString& zimId);
    ZimItemWidget* getZimWidget(int row) const;
    void setItemZimWidget(QListWidgetItem* item, const QString& title, const QIcon& icon);
};

#endif // MULTIZIMBUTTON_H
