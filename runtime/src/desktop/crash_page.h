#pragma once
#include <string>

#include "stage.h"

namespace desktop {

enum class AfterCrash { Start, Safe, Leave };
AfterCrash ask_after_crash(Stage& stage, const windows::Options& options, const std::string& logs, const std::string& game);  // nothing is asked if all went well

// A start that ends without start_over() was a crash, also if it left no log.
void start_begins();
void start_goes_on(bool shown);
void start_over();

}  // namespace desktop
