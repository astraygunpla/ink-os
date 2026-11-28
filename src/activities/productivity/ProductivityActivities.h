#pragma once

#include <cstdint>

class GfxRenderer;
class MappedInputManager;

enum class ProductivityApp : uint8_t { Calendar, Habits, Pomodoro };

bool openProductivityApp(ProductivityApp app, GfxRenderer& renderer, MappedInputManager& input);
