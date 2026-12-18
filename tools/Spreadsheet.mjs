// A table of rows that prints as a markdown table with every column padded to its widest cell, so
// it reads as a table in plain text as well as when rendered.
//
//   const sheet = new Spreadsheet([
//     "Encoder",                                   // a text column
//     { title: "Overall", precision: 2 },          // numbers shown with 2 decimals
//     { title: "Change", precision: 2, signed: true },
//   ]);
//   sheet.addRow(["LAME", 1.4321, -0.05]);
//   console.log(sheet.toMarkdown());
//
// Cells may be strings or numbers. Numbers are formatted with their column's precision when the
// table is printed, so rows can hold the raw values. A missing cell (undefined or null) is empty.
// A column whose cells are all numbers (ignoring empty ones) is right-aligned, so decimal points
// line up; any other column is left-aligned.
export class Spreadsheet {
  // @param columns Each a title string, or { title, precision = 2, signed = false }, where signed
  //   shows a "+" before positive numbers
  constructor(columns) {
    this.columns = columns.map((column) =>
      typeof column === "string" ? { title: column, precision: 2, signed: false } :
        { precision: 2, signed: false, ...column });
    this.rows = [];
  }

  // @param values One value per column: a string, a number, or undefined/null for an empty cell
  addRow(values) {
    this.rows.push(values);
    return this;
  }

  // @return The table as markdown lines: the header, the alignment separator, then each row
  toMarkdownLines() {
    const cells = this.rows.map((row) => this.columns.map((column, c) => this.#formatCell(row[c], column)));
    const layout = this.columns.map((column, c) => {
      const values = this.rows.map((row) => row[c]).filter((value) => value !== undefined && value !== null);
      return {
        width: Math.max(3, column.title.length, ...cells.map((row) => row[c].length)),
        isRightAligned: values.length > 0 && values.every((value) => typeof value === "number"),
      };
    });
    const pad = (text, c) =>
      layout[c].isRightAligned ? text.padStart(layout[c].width) : text.padEnd(layout[c].width);
    const line = (texts) => `| ${texts.map(pad).join(" | ")} |`;
    const separator = layout.map(({ width, isRightAligned }) =>
      isRightAligned ? "-".repeat(width + 1) + ":" : "-".repeat(width + 2));
    return [
      line(this.columns.map((column) => column.title)),
      `|${separator.join("|")}|`,
      ...cells.map(line),
    ];
  }

  // @return The table as one markdown string
  toMarkdown() {
    return this.toMarkdownLines().join("\n");
  }

  #formatCell(value, column) {
    if (value === undefined || value === null) {
      return "";
    }
    if (typeof value !== "number") {
      return String(value);
    }
    let text = value.toFixed(column.precision);
    // Values that round to zero show as zero, without a sign ("-0.00" would suggest a change)
    if (Number(text) === 0) {
      text = (0).toFixed(column.precision);
    } else if (column.signed && value > 0) {
      text = "+" + text;
    }
    return text;
  }
}
