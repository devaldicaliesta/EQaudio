#pragma once

#include "config.h"

namespace eqa {

struct Coefficients {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

Coefficients designFilter(const FilterSpec& spec, double sampleRate, bool matched);
double responseDb(const Coefficients& c, double frequency, double sampleRate);
double analogResponseDb(const FilterSpec& spec, double frequency);
bool isStable(const Coefficients& c);

}
