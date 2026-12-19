#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <iostream>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>


namespace vium {
  constexpr char ESC = '\x1b';
  constexpr char BACKSPACE = 127;
  constexpr char BACKSPACE_ALT = '\b';
  constexpr char ENTER = '\r';
  constexpr char CTRL_D = 4;
  constexpr char CTRL_U = 21;
  constexpr uint8_t CURSOR_POS_RCV_BUF_SIZE = 32;

  enum class modes : uint8_t{
    NORMAL = 0,
    INSERT = 1,
    COMMAND = 2
  };

  // write to stdout with error handling
  inline void safe_write(const char* buf, size_t n) {
    size_t remaining = n;
    while (remaining > 0) {
      int bytes_written = write(STDOUT_FILENO, buf, remaining);
      if (bytes_written <= 0) {
        std::exit(1);
      }
      remaining -= bytes_written;
      buf += bytes_written;
    }
  }

  inline void push(const std::string& ansi_code) {
    // const std::string tstring = "\x1b" + ansi_code + "\x1b[0m";
    const std::string tstring = "\x1b" + ansi_code;
    safe_write(tstring.c_str(), tstring.size());
  }

  inline void get_cursor_pos(int* row, int* col) {
    safe_write("\x1b[6n", 4);
    char buf[CURSOR_POS_RCV_BUF_SIZE];
    char c = '\0';
    int read_idx = 0;
    while (c != 'R') {
      int bytes_read = read(STDIN_FILENO, &c, 1);
      if (bytes_read != 1) {
        std::exit(1);
      }
      buf[read_idx] = c;
      read_idx++;
    }
    buf[read_idx] = '\0';
    if (sscanf(buf, "\x1b[%d;%dR", row, col) != 2) {
      std::exit(1);
    }
  }

  // raw functions don't update the internal state
  // and simply request an action from the terminal
  namespace raw {

    // set cursor top left
    inline void set_cursor_home() {
      vium::push("[H");
    }

    // set cursor bottom left
    inline void set_cursor_end() {
      vium::push("[999E");
    }

    inline void save_cursor_pos() {
      vium::push("[s");
    }

    inline void restore_cursor_pos() {
      vium::push("[u");
    }

    inline void clear_curr_line() {
      vium::push("[2K");
    }

    inline void move_cursor_start_next() {
      vium::push("[1E");
    }
  }

  inline struct winsize get_window_size() {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1 || ws.ws_col == 0) {
      std::cerr << "ioctl failed" << std::endl;
      std::exit(1);
    }
    return ws;
  }

  inline void clear_screen() {
    vium::push("[2J");
  }

  struct state {
    std::vector<std::string> rows;

    bool has_cr;
    bool ends_with_newline;
    modes mode;
    const char *filepath;
    std::string command;
    bool should_exit;
    size_t cursor_row;
    size_t cursor_col;
    size_t saved_cursor_col;

    size_t row_start;
    size_t row_end;
    size_t col_start;
    size_t col_end;

    // for debugging only (for now)
    char last_inputted_char;

    state() :
      has_cr{false},
      ends_with_newline{false},
      mode{modes::NORMAL},
      filepath{},
      should_exit{false},
      cursor_row{},
      cursor_col{},
      saved_cursor_col{},
      row_start{},
      col_start{}
    {
      struct winsize windowsize = get_window_size();
      row_end = std::max(static_cast<int>(windowsize.ws_row), 2) - 2;
      col_end = std::max(static_cast<int>(windowsize.ws_col), 1) - 1;
    }
    void transition_to_insert() {
      saved_cursor_col = cursor_col;
      mode = vium::modes::INSERT;
    }
    void transition_to_normal() {
      saved_cursor_col = cursor_col;
      mode = vium::modes::NORMAL;
    }
    void transition_to_command() {
      saved_cursor_col = cursor_col;
      cursor_col = col_start + 1;
      command = ":";
      mode = vium::modes::COMMAND;
    }
    void cursor_up(size_t num_spaces) {
      num_spaces = std::min(num_spaces, cursor_row);
      cursor_row-=num_spaces;
      // cursor column cannot exceed the length of the new row
      size_t curr_row_last_col = rows[cursor_row].size() > 0 ? rows[cursor_row].size() - 1 : 0;
      cursor_col = std::min(saved_cursor_col, curr_row_last_col);
    }
    void cursor_down(size_t num_spaces) {
      num_spaces = std::min(num_spaces, rows.size() - 1 - cursor_row);
      cursor_row+=num_spaces;
      // cursor column cannot exceed the length of the new row
      size_t curr_row_last_col = rows[cursor_row].size() > 0 ? rows[cursor_row].size() - 1 : 0;
      cursor_col = std::min(saved_cursor_col, curr_row_last_col);
    }
    void cursor_left(size_t num_spaces) {
      num_spaces = std::min(num_spaces, cursor_col);
      if (num_spaces > 0) {
        // only update saved column position if we actually moved horizontally
        cursor_col -= num_spaces;
        if (mode != modes::COMMAND) {
          saved_cursor_col = cursor_col;
        }
      }
    }
    void cursor_right(size_t num_spaces) {
      size_t curr_row_last_col;
      if (mode == modes::INSERT) {
        // we can go 1 past the last column in insert mode unless the row length is 0
        curr_row_last_col = rows[cursor_row].size() > 0 ? rows[cursor_row].size() : 0;
      }
      else if (mode == modes::COMMAND) {
        // we can go as far as the window allows
        curr_row_last_col = col_end;
      }
      else {
        curr_row_last_col = rows[cursor_row].size() > 0 ? rows[cursor_row].size() - 1 : 0;
      }
      num_spaces = std::min(num_spaces, curr_row_last_col - cursor_col);
      if (num_spaces > 0) {
        // only update saved column position if we actually moved horizontally
        cursor_col+=num_spaces;
        if (mode != modes::COMMAND) {
          saved_cursor_col = cursor_col;
        }
      }
    }
    void scroll_up(size_t num_rows) {
      num_rows = std::min(num_rows, row_start);
      row_start -= num_rows;
      row_end -= num_rows;
    }
    void scroll_down(size_t num_rows) {
      num_rows = std::min(num_rows, rows.size() - 1 - row_end);
      row_start += num_rows;
      row_end += num_rows;
    }
    void scroll_left(size_t num_cols) {
      num_cols = std::min(num_cols, col_start);
      col_start -= num_cols;
      col_end -= num_cols;
    }
    void scroll_right(size_t num_cols) {
      size_t curr_row_last_col = rows[cursor_row].size() > 0 ? rows[cursor_row].size() - 1 : 0;
      num_cols = std::min(num_cols, curr_row_last_col - col_end);
      col_start += num_cols;
      col_end += num_cols;
    }
    void write_to_end_of_line(const std::string& text, size_t start_col) {
      size_t max_allowed_chars = col_end - start_col + 1;
      safe_write(text.data(), std::min(text.size(), max_allowed_chars));
    }

    void scroll_window_to_cursor() {
      // scroll to col
      if (cursor_col < col_start) {
        scroll_left(col_start - cursor_col);
      }
      else if (cursor_col > col_end) {
        scroll_right(cursor_col - col_end);
      }

      // scroll to row
      if (cursor_row < row_start) {
        scroll_up(row_start - cursor_row);
      }
      else if (cursor_row > row_end) {
        scroll_down(cursor_row - row_end);
      }
    }

    // update the cursor's position visually
    void update_cursor_pos_on_screen() {
      size_t row = cursor_row - row_start;
      size_t col = cursor_col - col_start;
      // update position visually
      vium::push("[" + std::to_string(row + 1) + ";" + std::to_string(col + 1) +"H");
    }

    void update_cursor_pos_on_screen_cmd() {
      size_t row = row_end - row_start + 1;
      size_t col = cursor_col - col_start;
      vium::push("[" + std::to_string(row + 1) + ";" + std::to_string(col + 1) + "H");
    }

    void update_window_size() {
      struct winsize new_win_sz = get_window_size();
      row_end = std::max(static_cast<int>(new_win_sz.ws_row), 2) - 2 + row_start;
      col_end = std::max(static_cast<int>(new_win_sz.ws_col), 1) - 1 + col_start;
    }
  };

}
