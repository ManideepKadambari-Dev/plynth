#pragma once

class QDialog;
class QWidget;

namespace plynth::app {

// Tells the user once about each crash of the app since it last started: when it happened, where the crash files
// are and how to report it. Does nothing when there was no crash. Nothing is sent anywhere.
void showCrashNotice(QWidget* parent);

// For checks only: shows the notice with a made up crash, without waiting and without marking anything. The
// caller owns the returned dialog.
QDialog* showCrashNoticeForCheck(QWidget* parent);

// Keeps every Qt log message for the crash file, then passes it on to the handler that was there before.
void keepLogForCrashes();

}
