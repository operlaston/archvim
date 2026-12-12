#include <cstdint>
#include <cstdio>
#include <string>
#include <iostream>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>


namespace vium {
  constexpr char ESC = '\x1b';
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


  // set cursor bottom left
  inline void set_cursor_bl() {
    vium::push("[999E");
  }

  // set cursor top left
  inline void set_cursor_home() {
    vium::push("[H");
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

  inline void move_cursor_right(int num_spaces) {
    vium::push("[" + std::to_string(num_spaces) + "C");
  }

  inline void move_cursor_left(int num_spaces) {
    vium::push("[" + std::to_string(num_spaces) + "D");
  }

  inline void move_cursor_up(int num_spaces) {
    vium::push("[" + std::to_string(num_spaces) + "A");
  }

  inline void move_cursor_down(int num_spaces) {
    vium::push("[" + std::to_string(num_spaces) + "B");
  }

  inline void move_cursor_start_next() {
    vium::push("[1E");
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
    inline static std::vector<std::string> rows{};

    modes mode;
    std::string btext;
    std::string command;
    bool should_exit;
    size_t cursor_row;
    size_t cursor_col;

    size_t row_start;
    size_t row_end;
    size_t col_start;
    size_t col_end;

    state() :
      mode{modes::NORMAL},
      btext{"-- NORMAL --"},
      should_exit{false},
      cursor_row{},
      cursor_col{},
      row_start{},
      col_start{}
    {
      struct winsize windowsize = get_window_size();
      row_end = windowsize.ws_row - 2;
      col_end = windowsize.ws_col - 1;
    }
    void transition_to_insert() {
      mode = vium::modes::INSERT;
      btext = "-- INSERT --";
    }
    void transition_to_normal() {
      mode = vium::modes::NORMAL;
      btext = "-- NORMAL --";
    }
    void transition_to_command() {
      mode = vium::modes::COMMAND;
      // set cursor to bottom of screen and beginning of the line
      set_cursor_bl();
      btext = ":";
      command = "";
      move_cursor_right(1);
    }
    void cursor_up(size_t num_spaces) {
      if (num_spaces > cursor_row) {
        size_t row_diff = row_end - row_start;
        cursor_row = 0;
        row_start = 0;
        row_end = row_diff;
      }
      else {
        cursor_row-=num_spaces;
        if (num_spaces > cursor_row - row_start) {
          scroll_up(num_spaces - (cursor_row - row_start));
        }
      }
    }
    void cursor_down(size_t num_spaces) {
      if (num_spaces > rows.size() - 1 - cursor_row) {
        size_t row_diff = row_end - row_start;
        cursor_row = rows.size() - 1;
        row_end = rows.size() - 1;
        row_start = row_end - row_diff;
      }
      else {
        cursor_row+=num_spaces;
        if (num_spaces > row_end - cursor_row) {
          scroll_down(num_spaces - (row_end - cursor_row));
        }
      }
    }
    void cursor_left(int num_spaces) {
      cursor_col-=num_spaces;
    }
    void cursor_right(int num_spaces) {
      cursor_col+=num_spaces;
    }
    void scroll_down(size_t num_rows) {
      if (row_end + num_rows >= rows.size()) {
        num_rows = rows.size() - row_end - 1;
      }
      row_start += num_rows;
      row_end += num_rows;
    }
    void scroll_up(size_t num_rows) {
      if (num_rows > row_start) {
        num_rows = row_start;
      }
      row_start -= num_rows;
      row_end -= num_rows;
    }
  };

  // set cursor position given absolute row and col
  inline void set_cursor_pos(size_t row, size_t col, const state& editor) {
    row -= editor.row_start;
    col -= editor.col_start;
    vium::push("[" + std::to_string(row + 1) + ";" + std::to_string(col + 1) +"H");
  }
}
