#include "notes-smoke.hpp"

#include "capture.hpp"
#include "editor.hpp"
#include "state-marker.hpp"

#include <QApplication>
#include <QByteArray>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QKeyEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScopeGuard>
#include <QScreen>
#include <QTemporaryDir>
#include <QWindow>
#include <QtTest/QTest>

namespace {
using Mode = CaptureEditor::CaptureMode;

CaptureData notesCapture() {
  CaptureData capture;
  capture.monitor.geometry = {0, 0, 800, 600};
  capture.monitor.pixelSize = {800, 600};
  capture.monitor.scale = 1;
  capture.previewSize = {800, 600};
  capture.source = QImage(800, 600, QImage::Format_ARGB32_Premultiplied);
  capture.source.fill(QColor(QStringLiteral("#e8edf2")));
  QPainter painter(&capture.source);
  for (int row = 0; row < 12; ++row)
    painter.fillRect(60, 40 + row * 45, 200 + (row * 97) % 420, 14,
                     QColor(QStringLiteral("#8fa3b5")));
  return capture;
}

void drag(CaptureEditor &editor, const QPointF &from, const QPointF &to) {
  const QPoint a = editor.annotationPointToWidgetForTest(from).toPoint();
  const QPoint b = editor.annotationPointToWidgetForTest(to).toPoint();
  QTest::mouseMove(&editor, a);
  QTest::mousePress(&editor, Qt::LeftButton, Qt::NoModifier, a);
  QTest::mouseMove(&editor, (a + b) / 2);
  QTest::mouseMove(&editor, b);
  QTest::mouseRelease(&editor, Qt::LeftButton, Qt::NoModifier, b);
}

bool write(CaptureEditor &editor, const QString &note) {
  QPlainTextEdit *field = editor.noteEditorForTest();
  if (!field)
    return false;
  QTest::keyClicks(field, note);
  QTest::keyClick(field, Qt::Key_Return);
  return !editor.noteEditorForTest();
}

const Annotation *numbered(const CaptureEditor &editor, int number) {
  for (const Annotation &annotation : editor.currentAnnotationsForTest()) {
    if (annotation.number == number)
      return &annotation;
  }
  return nullptr;
}

QPoint badgePoint(const CaptureEditor &editor, int number) {
  const Annotation *annotation = numbered(editor, number);
  return annotation ? editor
                          .annotationPointToWidgetForTest(
                              annotationBadge(*annotation,
                                              editor.currentCanvasForTest())
                                  .start)
                          .toPoint()
                    : QPoint();
}

/// The switch is written on a worker. An editor opened before that is done
/// would still start with notes on.
void switchNotesOff() {
  setStateMarker(QStringLiteral("notes-on"), false);
  finishSavingStateMarkers();
}

/// Three layers: an arrow and a rectangle with a note, an ellipse without.
bool drawNoted(CaptureEditor &editor, QString &error) {
  editor.resize(1100, 800);
  editor.show();
  QTest::keyClick(&editor, Qt::Key_N);
  QTest::keyClick(&editor, Qt::Key_A);
  drag(editor, {520, 420}, {330, 260});
  if (!write(editor, QStringLiteral("make this wider"))) {
    error = QStringLiteral("Drawing with notes on did not ask for a note");
    return false;
  }
  QTest::keyClick(&editor, Qt::Key_R);
  drag(editor, {80, 80}, {300, 160});
  if (!write(editor, QStringLiteral("remove this"))) {
    error = QStringLiteral("The rectangle did not ask for a note");
    return false;
  }
  // Drawing on puts an empty note away and starts the next layer at once.
  QTest::keyClick(&editor, Qt::Key_E);
  drag(editor, {560, 100}, {720, 200});
  if (!editor.noteEditorForTest()) {
    error = QStringLiteral("The ellipse did not ask for a note");
    return false;
  }
  return true;
}

bool checkNumbers(const QString &outputRoot, QString &error) {
  CaptureEditor editor(notesCapture(), Mode::File);
  if (!drawNoted(editor, error))
    return false;
  if (!editor.grab().save(outputRoot + QStringLiteral("-notes-editor.png")))
    return false;
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_Escape);
  if (!editor.isVisible() || editor.noteEditorForTest()) {
    error = QStringLiteral("Escape in a note must close the note alone");
    return false;
  }
  if (annotationNotesText(editor.currentAnnotationsForTest()) !=
      QStringLiteral("1. make this wider\n2. remove this")) {
    error = QStringLiteral("Notes read wrong: %1")
                .arg(annotationNotesText(editor.currentAnnotationsForTest()));
    return false;
  }
  if (editor.currentCanvasForTest() != QRectF(0, 0, 800, 600)) {
    error = QStringLiteral("A badge grew the canvas");
    return false;
  }
  if (!editor.renderCurrentOutput().save(outputRoot +
                                         QStringLiteral("-notes-output.png")))
    return false;

  // A click on a number opens its note, whatever tool is in hand.
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                    badgePoint(editor, 2));
  QPlainTextEdit *field = editor.noteEditorForTest();
  if (!field || field->toPlainText() != QStringLiteral("remove this")) {
    error = QStringLiteral("A click on the number did not open its note");
    return false;
  }
  QTest::keyClick(field, Qt::Key_Return, Qt::ShiftModifier);
  QTest::keyClicks(field, QStringLiteral("please"));
  QTest::keyClick(field, Qt::Key_Return);
  if (annotationNotesText(editor.currentAnnotationsForTest()) !=
      QStringLiteral("1. make this wider\n2. remove this\n   please")) {
    error = QStringLiteral("An edited note was not kept");
    return false;
  }
  // The words are an undo step of their own.
  QTest::keyClick(&editor, Qt::Key_Z, Qt::ControlModifier);
  if (!numbered(editor, 2) ||
      numbered(editor, 2)->note != QStringLiteral("remove this")) {
    error = QStringLiteral("Undo did not bring the old note back");
    return false;
  }

  // Deleting the first layer closes the numbers up; undo opens them again.
  QTest::keyClick(&editor, Qt::Key_V);
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                    editor.annotationPointToWidgetForTest({425, 340}).toPoint());
  QTest::keyClick(&editor, Qt::Key_Delete);
  if (editor.annotationCountForTest() != 2 || !numbered(editor, 1) ||
      numbered(editor, 1)->note != QStringLiteral("remove this")) {
    error = QStringLiteral("Numbers did not close up after a delete");
    return false;
  }
  QTest::keyClick(&editor, Qt::Key_Z, Qt::ControlModifier);
  if (!numbered(editor, 1) ||
      numbered(editor, 1)->note != QStringLiteral("make this wider")) {
    error = QStringLiteral("Undo did not restore the numbers");
    return false;
  }
  // A key the field does not take must not reach the tools under it.
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                    badgePoint(editor, 1));
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_D, Qt::ControlModifier);
  if (editor.armedToolForTest() == CaptureEditor::Tool::Redact) {
    error = QStringLiteral("A key typed in a note changed the tool");
    return false;
  }
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_Return);
  QTest::keyClick(&editor, Qt::Key_N);
  finishSavingStateMarkers();
  return true;
}

void openNote(CaptureEditor &editor, int number) {
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                    badgePoint(editor, number));
}

void repeatKey(QWidget &target, Qt::Key key) {
  QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier, QString(), true);
  QApplication::sendEvent(&target, &event);
}

/// What a person does around an open note: holding keys, undoing, selecting,
/// resizing the window, and drawing more than the log keeps.
bool checkHandling(QString &error) {
  const auto fail = [&](const char *what) {
    error = QString::fromUtf8(what);
    return false;
  };
  CaptureEditor editor(notesCapture(), Mode::File);
  if (!drawNoted(editor, error))
    return false;

  // Undo in the empty field takes back the layer it was opened for.
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_Z, Qt::ControlModifier);
  if (editor.noteEditorForTest() || editor.annotationCountForTest() != 2)
    return fail("Undo in an empty note did not take the layer back");

  // Held keys close the note and nothing else.
  for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Escape}) {
    openNote(editor, 1);
    if (!editor.noteEditorForTest())
      return fail("The note did not open");
    QTest::keyClick(editor.noteEditorForTest(), key);
    repeatKey(editor, key);
    if (!editor.isVisible() || editor.exportingForTest() ||
        editor.statusForTest().startsWith(QStringLiteral("Saving")))
      return fail("A held key went on to the editor");
  }

  // A kept note stays in sight and a click on it opens it.
  const QRectF label = editor.noteLabelRectForTest(0);
  if (label.isEmpty() || !editor.rect().contains(label.toAlignedRect()))
    return fail("A kept note is not shown");
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                    label.center().toPoint());
  if (!editor.noteEditorForTest() ||
      editor.noteEditorForTest()->toPlainText() !=
          QStringLiteral("make this wider") ||
      !editor.noteLabelRectForTest(0).isEmpty())
    return fail("A click on a shown note did not open it");
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_Return);

  // New words leave the layer where it was in the stack.
  const quint64 bottom = editor.currentAnnotationsForTest().constFirst().id;
  openNote(editor, 1);
  QTest::keyClicks(editor.noteEditorForTest(), QStringLiteral("!"));
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_Return);
  if (numbered(editor, 1)->note != QStringLiteral("make this wider!") ||
      editor.currentAnnotationsForTest().constFirst().id != bottom)
    return fail("Editing a note changed the order of the layers");

  // A long note is shown whole at once, clear of its number, and the field stays
  // inside a window that shrinks.
  openNote(editor, 1);
  const int oneLine = editor.noteEditorForTest()->height();
  QTest::keyClicks(editor.noteEditorForTest(),
                   QString(QStringLiteral(" and longer")).repeated(6));
  const QRect grown = editor.noteEditorForTest()->geometry();
  if (grown.height() <= oneLine || grown.contains(badgePoint(editor, 1)))
    return fail("A long note grew over its number");
  editor.resize(700, 500);
  QTest::qWait(20);
  if (!editor.noteEditorForTest() ||
      !editor.rect().contains(editor.noteEditorForTest()->geometry()))
    return fail("The note field left the window");
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_Return);
  editor.resize(1100, 800);
  QTest::qWait(20);

  // The corner handle of a selected layer is not lost under its number, and
  // Ctrl+click on a number selects.
  QTest::keyClick(&editor, Qt::Key_V);
  QTest::mouseClick(
      &editor, Qt::LeftButton, Qt::NoModifier,
      editor.annotationPointToWidgetForTest({300, 120}).toPoint());
  drag(editor, {80, 80}, {60, 100});
  if (editor.noteEditorForTest() ||
      QLineF(numbered(editor, 2)->start, {60, 100}).length() > 2)
    return fail("The corner of a numbered layer could not be dragged");
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::ControlModifier,
                    badgePoint(editor, 1));
  if (editor.noteEditorForTest())
    return fail("Ctrl+click on a number opened its note");

  // Every way out takes the words along.
  openNote(editor, 1);
  QTest::keyClicks(editor.noteEditorForTest(), QStringLiteral("?"));
  QTest::mouseClick(
      &editor, Qt::LeftButton, Qt::NoModifier,
      editor.toolbarButtonCenterForTest(QStringLiteral("tool-line")));
  if (editor.noteEditorForTest() ||
      !numbered(editor, 1)->note.endsWith(QLatin1Char('?')))
    return fail("The toolbar dropped an open note");

  // The log keeps 100 steps; notes must not halve that.
  CaptureEditor many(notesCapture(), Mode::File);
  many.resize(1100, 800);
  many.show();
  QTest::keyClick(&many, Qt::Key_L);
  for (int line = 0; line < 60; ++line) {
    const int row = line / 12;
    const QPointF top(50 + line % 12 * 60, 40 + row * 110);
    drag(many, top, top + QPointF(0, 60));
    if (!write(many, QString::number(line)))
      return fail("A line did not ask for a note");
  }
  if (many.annotationCountForTest() != 60 ||
      annotationNotesText(many.currentAnnotationsForTest())
              .count(QLatin1Char('\n')) != 59)
    return fail("Layers with notes were dropped from the log");
  QTest::keyClick(&editor, Qt::Key_N);
  finishSavingStateMarkers();
  return true;
}

/// Drags a numbered layer across the picture and out of it, and compares what
/// is on the surface with a full repaint after every step.
bool checkRepaint(QString &error) {
  CaptureEditor editor(notesCapture(), Mode::File);
  if (!drawNoted(editor, error))
    return false;
  QTest::keyClick(editor.noteEditorForTest(), Qt::Key_Return);
  QTest::keyClick(&editor, Qt::Key_V);
  const auto at = [&](const QPointF &point) {
    return editor.annotationPointToWidgetForTest(point).toPoint();
  };
  // Held by the head: the area around the pointer is repainted anyway, and the
  // number at the tail has to be outside it to show that it is on its own.
  const QVector<QPoint> path{at({360, 285}), at({420, 200}), at({250, 330}),
                             at({200, 160}), at({460, 400}), at({620, 480}),
                             at({560, 300}), at({300, 250})};
  QTest::mouseMove(&editor, path.first());
  QTest::mousePress(&editor, Qt::LeftButton, Qt::NoModifier, path.first());
  for (qsizetype step = 1; step < path.size(); ++step) {
    QTest::mouseMove(&editor, path.at(step));
    // Moves are painted at the pace of the display, so give the frame time to
    // land. Pixels outside its damage stay stale however long this waits.
    const auto settled = [&] {
      const QImage shown = editor.screen()
                               ->grabWindow(editor.winId())
                               .toImage()
                               .convertToFormat(QImage::Format_RGB32);
      return !shown.isNull() &&
             shown == editor.grab().toImage().convertToFormat(
                          QImage::Format_RGB32);
    };
    if (!QTest::qWaitFor(settled, 1000)) {
      error = QStringLiteral("Dragging a numbered layer left stale pixels at "
                             "step %1")
                  .arg(step);
      return false;
    }
  }
  QTest::mouseRelease(&editor, Qt::LeftButton, Qt::NoModifier, path.last());
  if (!numbered(editor, 1) || numbered(editor, 1)->start == QPointF(520, 420)) {
    error = QStringLiteral("The numbered layer did not move");
    return false;
  }
  QTest::keyClick(&editor, Qt::Key_N);
  finishSavingStateMarkers();
  return true;
}

/// Notes off must leave markers as they were, and layers that are out of
/// sight, upside down or copied must not get a note in the way.
bool checkEdges(QString &error) {
  const auto fail = [&](const char *what) {
    error = QString::fromUtf8(what);
    return false;
  };
  const auto open = [](CaptureEditor &editor) {
    editor.resize(1100, 800);
    editor.show();
  };
  const auto at = [](CaptureEditor &editor, const QPointF &point) {
    return editor.annotationPointToWidgetForTest(point).toPoint();
  };
  {
    CaptureEditor editor(notesCapture(), Mode::File);
    open(editor);
    QTest::keyClick(&editor, Qt::Key_C);
    for (const int x : {200, 350, 500})
      QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                        at(editor, {qreal(x), 300}));
    QTest::mouseDClick(&editor, Qt::LeftButton, Qt::NoModifier,
                       at(editor, {500, 300}));
    if (editor.noteEditorForTest())
      return fail("A marker asked for a note with notes off");
    QTest::keyClick(&editor, Qt::Key_V);
    QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                      at(editor, {200, 300}));
    QTest::keyClick(&editor, Qt::Key_Delete);
    if (numbered(editor, 1) || !numbered(editor, 2) || !numbered(editor, 3))
      return fail("Markers were renumbered with notes off");
  }
  CaptureEditor editor(notesCapture(), Mode::File);
  open(editor);
  QTest::keyClick(&editor, Qt::Key_N);
  const auto off = qScopeGuard(switchNotesOff);
  // A line going up has its note below the tail, off the line.
  QTest::keyClick(&editor, Qt::Key_L);
  drag(editor, {120, 420}, {160, 220});
  if (!write(editor, QStringLiteral("up")))
    return fail("The line did not ask for a note");
  const QRectF label = editor.noteLabelRectForTest(0);
  if (label.isEmpty() || label.top() < at(editor, {120, 420}).y())
    return fail("The note of a rising line covers it");

  // Copies keep coming, and only the drawn layer asks for a note.
  QTest::keyClick(&editor, Qt::Key_V);
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                    at(editor, {140, 320}));
  QTest::keyClick(&editor, Qt::Key_D, Qt::AltModifier);
  QTest::keyClick(&editor, Qt::Key_D, Qt::AltModifier);
  if (editor.noteEditorForTest() || editor.annotationCountForTest() != 3 ||
      !numbered(editor, 3) || !numbered(editor, 3)->note.isEmpty())
    return fail("Alt+D could not be repeated with notes on");

  // Zoomed in until the number has left the view, its note is gone too.
  for (int step = 0; step < 40; ++step)
    QTest::keyClick(&editor, Qt::Key_Plus, Qt::ControlModifier);
  if (!QRectF(editor.rect()).contains(at(editor, {120, 420})) &&
      !editor.noteLabelRectForTest(0).isEmpty())
    return fail("The note of a number out of view is shown");
  if (QRectF(editor.rect()).contains(at(editor, {120, 420})))
    return fail("Zooming did not move the number out of view");
  QTest::keyClick(&editor, Qt::Key_0);

  // Closing the window from outside ends the note and the editor at once.
  QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                    editor.noteLabelRectForTest(0).center().toPoint());
  if (!editor.noteEditorForTest())
    return fail("The note did not open");
  QTest::keyClicks(editor.noteEditorForTest(), QStringLiteral("!"));
  QCloseEvent close;
  QCoreApplication::sendEvent(editor.windowHandle(), &close);
  if (!QTest::qWaitFor([&] { return !editor.isVisible(); }, 5000) ||
      numbered(editor, 1)->note != QStringLiteral("up!"))
    return fail("Closing the window with an open note did not close it");

  // No number for a layer that the picture does not show.
  Annotation outside;
  outside.number = 1;
  outside.start = {-90, -90};
  outside.end = {-40, -40};
  const CaptureData capture = notesCapture();
  const auto render = [&](const QVector<Annotation> &layers) {
    return renderCapture(capture, {0, 0, 800, 600}, layers,
                         BackgroundStyle::None, false,
                         CanvasBoundaryMode::Image);
  };
  if (render({outside}) != render({}))
    return fail("A layer outside the picture left its number in it");
  // At a fractional scale the list is as wide as the picture.
  CaptureData scaled = notesCapture();
  scaled.monitor.scale = 800.0 / 601.0;
  scaled.previewSize = {601, 451};
  outside.note = QStringLiteral("note");
  for (int width = 430; width < 800; ++width) {
    const QImage plain(width, 60, QImage::Format_RGB32);
    if (appendNotes(scaled, plain, {outside}).width() != width)
      return fail("Notes below the picture made it wider");
  }
  return true;
}

/// The keys that take the notes along take an open text draft along too.
bool checkTextDraft(QString &error) {
  for (const Qt::KeyboardModifier modifier :
       {Qt::ShiftModifier, Qt::AltModifier}) {
    CaptureEditor editor(notesCapture(), Mode::File);
    editor.setProcessLauncherForTest(
        [](const QString &, const QStringList &) { return true; });
    editor.resize(1100, 800);
    editor.show();
    QTest::keyClick(&editor, Qt::Key_T);
    QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier,
                      editor.annotationPointToWidgetForTest({300, 300}).toPoint());
    auto *draft = editor.findChild<QPlainTextEdit *>();
    if (!draft || !draft->isVisible()) {
      error = QStringLiteral("The text tool opened no draft");
      return false;
    }
    QTest::keyClicks(draft, QStringLiteral("draft"));
    QTest::keyClick(draft, Qt::Key_C, Qt::ControlModifier | modifier);
    editor.waitForExport();
    if (editor.annotationCountForTest() != 1 || editor.isVisible()) {
      error = QStringLiteral("A text draft was left out of the output");
      return false;
    }
  }
  return true;
}

bool checkSidecar(QString &error) {
  Annotation annotation;
  annotation.id = 7;
  annotation.number = 1;
  annotation.note = QStringLiteral("строка\nline");
  annotation.end = {40, 40};
  Operation op;
  op.annotations = {annotation};
  OperationLog log;
  Operation edit = op;
  edit.type = Operation::Type::Note;
  log.ops = {op, edit};
  log.index = 2;
  const QTemporaryDir directory;
  const QString path = directory.filePath(QStringLiteral("log.json"));
  OperationLog loaded;
  if (!saveOperationLog(path, log, error) ||
      !loadOperationLog(path, loaded, error))
    return false;
  if (loaded.ops.size() != 2 ||
      loaded.ops.last().type != Operation::Type::Note ||
      loaded.ops.last().annotations.constFirst().note != annotation.note) {
    error = QStringLiteral("A note was lost in the operation log");
    return false;
  }
  return true;
}

/// Long, multi-line and high-density notes, below a narrow picture.
bool checkNotesBelow(const QString &outputRoot, QString &error) {
  CaptureData capture = notesCapture();
  capture.monitor.scale = 2;
  capture.previewSize = {200, 150};
  capture.monitor.geometry = {0, 0, 200, 150};
  capture.source = capture.source.scaled(400, 300);
  Annotation first;
  first.kind = Annotation::Kind::Rectangle;
  first.start = {60, 50};
  first.end = {150, 100};
  first.number = 1;
  first.note = QStringLiteral("Эта подпись не помещается в одну строку и "
                              "переносится по словам\nsecond line");
  Annotation second = first;
  second.number = 2;
  second.note = QString(90, QLatin1Char('w'));
  Annotation silent = first;
  silent.number = 3;
  silent.note.clear();
  const QImage plain = renderCapture(capture, {0, 0, 200, 150}, {first},
                                     BackgroundStyle::None, false);
  if (appendNotes(capture, plain, {silent}) != plain) {
    error = QStringLiteral("A picture without notes was changed");
    return false;
  }
  const QImage noted = appendNotes(capture, plain, {second, silent, first});
  if (noted.width() != 640 || noted.height() <= plain.height() + 200) {
    error = QStringLiteral("Notes below a narrow picture have a wrong size");
    return false;
  }
  return noted.save(outputRoot + QStringLiteral("-notes-narrow.png"));
}

bool checkOutputs(const QString &outputRoot, QString &error) {
  const QTemporaryDir directory;
  const auto script = [&](const QString &name, const QByteArray &body) {
    QFile file(directory.filePath(name));
    return file.open(QIODevice::WriteOnly) && file.write(body) == body.size() &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                               QFileDevice::ExeOwner);
  };
  // The helper gets the text and then the PNG; wl-copy gets the text alone.
  if (!script(QStringLiteral("helper"),
              "#!/bin/sh\ncat > \"$0.in\"\n"
              "head -c \"${2:-0}\" \"$0.in\" > \"$(dirname \"$0\")/text\"\n"
              "tail -c +$((${2:-0} + 1)) \"$0.in\" > \"$(dirname \"$0\")/clip\"\n") ||
      !script(QStringLiteral("wl-copy"),
              "#!/bin/sh\ncat > \"$(dirname \"$0\")/clip\"\n") ||
      !script(QStringLiteral("wl-paste"),
              "#!/bin/sh\ncat \"$(dirname \"$0\")/clip\"\n") ||
      !script(QStringLiteral("omarchy-notification-send"), "#!/bin/sh\n"))
    return false;
  const QByteArray oldPath = qgetenv("PATH");
  const QByteArray oldSaved = qgetenv("OMASNAP_SCREENSHOT_DIR");
  const auto restore = qScopeGuard([&] {
    qputenv("PATH", oldPath);
    oldSaved.isNull() ? qunsetenv("OMASNAP_SCREENSHOT_DIR")
                      : qputenv("OMASNAP_SCREENSHOT_DIR", oldSaved);
    setClipboardHelperProgramForTest({});
  });
  qputenv("PATH", QFile::encodeName(directory.path()) + ':' + oldPath);
  setClipboardHelperProgramForTest(directory.filePath(QStringLiteral("helper")));
  const auto read = [&](const QString &name) {
    QFile file(directory.filePath(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  };
  struct Case {
    Qt::Key key;
    Qt::KeyboardModifiers modifiers;
    bool image;
    bool below;
  };
  for (const Case &output :
       {Case{Qt::Key_Return, Qt::NoModifier, true, false},
        Case{Qt::Key_Return, Qt::ControlModifier, true, false},
        Case{Qt::Key_C, Qt::ControlModifier | Qt::AltModifier, true, true},
        Case{Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, false,
             false}}) {
    const QTemporaryDir saved;
    qputenv("OMASNAP_SCREENSHOT_DIR", QFile::encodeName(saved.path()));
    CaptureEditor editor(notesCapture(), Mode::File);
    editor.setProcessLauncherForTest(
        [](const QString &, const QStringList &) { return true; });
    if (!drawNoted(editor, error))
      return false;
    // What is still being typed belongs to the output. Enter keeps the note
    // and only the next one finishes; the others do both at once.
    QPlainTextEdit *field = editor.noteEditorForTest();
    QTest::keyClicks(field, QStringLiteral("why"));
    QTest::keyClick(field, output.key, output.modifiers);
    if (output.key == Qt::Key_Return)
      QTest::keyClick(&editor, output.key, output.modifiers);
    editor.waitForExport();
    const QStringList files =
        QDir(saved.path()).entryList({QStringLiteral("*.png")}, QDir::Files);
    const QByteArray expected =
        files.size() == 1
            ? (saved.filePath(files.first()) +
               QStringLiteral("\nNotes on the picture:\n1. make this wider\n"
                              "2. remove this\n3. why"))
                  .toUtf8()
            : QByteArray();
    const QByteArray text =
        read(output.image ? QStringLiteral("text") : QStringLiteral("clip"));
    if (expected.isEmpty() || text != expected ||
        output.image != read(QStringLiteral("clip")).startsWith("\x89PNG")) {
      error = QStringLiteral("Notes were copied wrong: %1")
                  .arg(QString::fromUtf8(text.first(
                      std::min<qsizetype>(text.size(), 300))));
      return false;
    }
    const QImage picture(saved.filePath(files.first()));
    const QImage plain = editor.renderCurrentOutput();
    if (picture.width() != plain.width() ||
        (picture.height() > plain.height()) != output.below ||
        picture.copy(plain.rect()).convertToFormat(QImage::Format_RGB32) !=
            plain.convertToFormat(QImage::Format_RGB32)) {
      error = QStringLiteral("The saved picture has the wrong content");
      return false;
    }
    if (output.below && !picture.save(outputRoot +
                                      QStringLiteral("-notes-below.png")))
      return false;
    switchNotesOff();
  }
  const QTemporaryDir saved;
  qputenv("OMASNAP_SCREENSHOT_DIR", QFile::encodeName(saved.path()));
  return checkTextDraft(error);
}
} // namespace

bool runNotesSmoke(const QString &outputRoot, QString &error) {
  const auto off = qScopeGuard(switchNotesOff);
  return checkSidecar(error) && checkNumbers(outputRoot, error) &&
         checkHandling(error) && checkEdges(error) && checkRepaint(error) && checkNotesBelow(outputRoot, error) &&
         checkOutputs(outputRoot, error);
}
