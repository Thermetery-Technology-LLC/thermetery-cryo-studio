// ============================================================================================
// cryo/app/csv_format.hpp — the one CSV writer in the app (E17 1C.2; format cryostudio-export-1,
// docs/export-formats.md "Rules for every CSV file").
//
// Dependency-free on purpose: standard library only, beside units.hpp, so libs/app code (spec
// 2E's run-record and sweep CSVs) and every app-layer builder call the same functions. The
// names csvField, csvNumber and writeStampLines are a contract.
//
//  - UTF-8, LF line endings (including after the last line), comma separator only (D-E17-5),
//    '.' decimal mark. snprintf reads the C locale; nothing in the app changes it.
//  - RFC 4180 quoting: a field is quoted only when it contains a comma, a double quote, CR or LF.
//  - Text cells only (E17 1C.7): a text cell that starts with = + - @ TAB or CR gets a leading
//    single quote before the quoting rule, so a spreadsheet shows it as text, not a formula.
//    Numbers (csvNumber, csvInt) are never passed through csvField: a builder writes them as
//    they are, so a negative number keeps its leading '-'.
//  - Reals are %.17g; counts and ids %lld; booleans true/false; a non-finite or absent value is
//    an empty field.
//  - The BOM (EF BB BF) is written by the call that starts the file: writeStampLines(lines, bom).
//    No GUI or CLI caller passes bom = false; the option exists for external schemas.
// ============================================================================================
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace cryo::app {

/// Ordered '# key: value' pairs (export_stamp's stampLines supplies them).
using CsvStampLines = std::vector<std::pair<std::string, std::string>>;

/// One TEXT cell. A leading = + - @ TAB or CR first gets a single quote in front (E17 1C.7);
/// then RFC 4180: quoted only when the text holds a comma, a double quote, CR or LF; quotes
/// doubled. Never pass a formatted number here.
std::string csvField(const std::string& s);

/// %.17g of a real value; NaN and +-inf give the empty string.
std::string csvNumber(double v);

/// %lld of a count, id, bin or iteration number.
std::string csvInt(long long v);

/// "true" or "false".
std::string csvBool(bool v);

/// The head of a file: the BOM when bom is true, then one '# key: value' line per pair, each
/// ending in LF. A CR or LF inside a value becomes a space so a stamp line stays one line. After
/// a comma inside a value, a piece that starts with = + - @ or TAB gets the same leading single
/// quote as a text cell (E17 1C.7), since a spreadsheet splits the line there. The caller
/// appends the header row and the data rows.
std::string writeStampLines(const CsvStampLines& lines, bool bom = true);

}  // namespace cryo::app
