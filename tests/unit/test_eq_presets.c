#include <string.h>

#include "check.h"
#include "eq.h"

static void every_builtin_is_a_valid_curve_and_they_differ(void)
{
    for (int first = 0; first < EQ_BUILTINS; first++) {
        EqSettings curve = eq_builtin(first);
        EqSettings clean = eq_sanitized(curve);
        CHECK(eq_same_curve(&curve, &clean));
        CHECK(strlen(eq_builtin_name(first)) > 0);
        for (int second = first + 1; second < EQ_BUILTINS; second++) {
            EqSettings other = eq_builtin(second);
            CHECK(!eq_same_curve(&curve, &other));
        }
    }
}

static void flat_is_the_default_curve(void)
{
    EqSettings flat = eq_builtin(0);
    EqSettings defaults = eq_defaults();
    CHECK(eq_same_curve(&flat, &defaults));
    CHECK(strcmp(eq_builtin_name(0), "Flat") == 0);
}

static void one_changed_value_makes_a_curve_custom(void)
{
    EqSettings curve = eq_builtin(1);
    EqSettings copy = curve;
    CHECK(eq_same_curve(&curve, &copy));
    copy.bands[3].q++;
    CHECK(!eq_same_curve(&curve, &copy));
    copy = curve;
    copy.bands[4].frequency++;
    CHECK(!eq_same_curve(&curve, &copy));
    copy = curve;
    copy.bands[0].gain--;
    CHECK(!eq_same_curve(&curve, &copy));
    copy = curve;
    copy.on = !copy.on;
    CHECK(eq_same_curve(&curve, &copy));
}

static void an_out_of_range_index_falls_back_to_flat(void)
{
    EqSettings low = eq_builtin(-1);
    EqSettings high = eq_builtin(EQ_BUILTINS);
    EqSettings flat = eq_builtin(0);
    CHECK(eq_same_curve(&low, &flat));
    CHECK(eq_same_curve(&high, &flat));
    CHECK(strcmp(eq_builtin_name(99), "Flat") == 0);
}

int main(void)
{
    every_builtin_is_a_valid_curve_and_they_differ();
    flat_is_the_default_curve();
    one_changed_value_makes_a_curve_custom();
    an_out_of_range_index_falls_back_to_flat();
    return check_report();
}
