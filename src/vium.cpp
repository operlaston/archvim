#include <cerrno>
#include <poll.h>
#include <csignal>
#include <signal.h>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <format>
#include <termios.h>
#include <unistd.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <iostream>
#include <vium.h>
#include <sys/stat.h>

termios old_term_mode;
sigset_t unblock_winch_sigset;
vium::state editor;
volatile sig_atomic_t is_win_resized = 0;

void draw_screen();

void restore_old_term_mode() { 
  tcsetattr(STDIN_FILENO, TCSAFLUSH, &old_term_mode);
}

void enable_raw_mode() { 
  if (tcgetattr(STDIN_FILENO, &old_term_mode) == -1) {
    std::exit(1);
  }
  std::atexit(restore_old_term_mode);
  termios raw_mode = old_term_mode;
  cfmakeraw(&raw_mode);
  tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw_mode);
}

void sigwinch_handler(int signum) {
  (void)signum;
  is_win_resized = 1;
}

void normal_mode(char c) {
  if (c == 'i') {
    editor.transition_to_insert();
  }
  else if (c == 'a') {
    editor.cursor_right(1);
    editor.transition_to_insert();
  }
  else if (c == 'I') {
    const std::string& curr_row = editor.rows[editor.cursor_row];
    bool set_cursor = false;
    for (size_t i = 0; i < curr_row.size(); i++) {
      if (curr_row[i] != ' ') {
        editor.cursor_col = i;
        set_cursor = true;
        break;
      }
    }
    if (!set_cursor) {
      editor.cursor_col = curr_row.size();
    }
    editor.transition_to_insert();
  }
  else if (c == 'A') {
    editor.cursor_col = editor.rows[editor.cursor_row].size();
    editor.transition_to_insert();
  }
  else if (c == ':') {
    editor.transition_to_command();
  }
  else if (c == 'j') {
    editor.cursor_down(1);
  }
  else if (c == 'k') {
    editor.cursor_up(1);
  }
  else if (c == 'h') {
    editor.cursor_left(1);
  }
  else if (c == 'l') {
    editor.cursor_right(1);
  }
  else if (c == vium::CTRL_D) {
    editor.cursor_down((editor.row_end - editor.row_start) / 2);
  }
  else if (c == vium::CTRL_U) {
    editor.cursor_up((editor.row_end - editor.row_start) / 2);
  }
  // so there is always a way out -- remove this later
  else if (c == 'q') {
    editor.should_exit = true;
  }
}

void insert_mode(char c) {
  if (c == vium::ESC) {
    editor.cursor_left(1);
    editor.transition_to_normal();
  }
  else if (c == vium::BACKSPACE || c == vium::BACKSPACE_ALT) {
    if (editor.cursor_col > 0) {
      editor.rows[editor.cursor_row].erase(editor.cursor_col - 1, 1);
      editor.cursor_left(1);
    }
    else if (editor.cursor_row > 0){
      std::string &prev_row = editor.rows[editor.cursor_row - 1];
      std::string &curr_row = editor.rows[editor.cursor_row];
      size_t new_cursor_col = prev_row.size() > 0 ? prev_row.size() : 0;
      prev_row += curr_row;
      editor.rows.erase(editor.rows.begin() + editor.cursor_row);
      editor.cursor_up(1);
      editor.cursor_right(new_cursor_col);
    }
  }
  else if (c == vium::ENTER) {
    std::string &curr_row = editor.rows[editor.cursor_row];
    size_t new_row_len = curr_row.size() - editor.cursor_col;
    std::string new_row = curr_row.substr(editor.cursor_col, new_row_len);
    // erase before emplacing as emplacing will invalidate the reference to curr_row
    curr_row.erase(editor.cursor_col, new_row_len);
    editor.rows.emplace(editor.rows.begin() + editor.cursor_row + 1,
        std::move(new_row));
    editor.cursor_down(1);
    editor.cursor_left(editor.cursor_col);
  }
  else {
    editor.rows[editor.cursor_row].insert(editor.cursor_col, 1, c);
    editor.cursor_right(1);
  }
}

void exec_command() {
  if (editor.command[0] == ':') {
    if (editor.command == ":q") {
      editor.should_exit = true;
    }
  }
}

void command_mode(char c) {
  if (c == vium::ESC) {
    editor.cursor_col = editor.saved_cursor_col;
    editor.transition_to_normal();
  }
  else if (c == vium::ENTER) {
    exec_command();
    editor.transition_to_normal();
  }
  else if (c == vium::BACKSPACE || c == vium::BACKSPACE_ALT) {
    if (editor.command.size() == 1) {
      editor.cursor_col = editor.saved_cursor_col;
      editor.transition_to_normal();
    }
    else {
      editor.command.erase(editor.command.size() - 1, 1);
      if (editor.command.size() < editor.col_end - editor.col_start) {
        editor.cursor_left(1);
      }
    }
  }
  else {
    editor.command += c;
    editor.cursor_right(1);
  }
}

void process_input() {
  char c;
  struct pollfd pfd = {
    STDIN_FILENO,
    POLLIN,
    0
  };

  while (ppoll(&pfd, 1, NULL, &unblock_winch_sigset) < 0) {
    if (errno == EINTR && is_win_resized) {
      editor.update_window_size();
      draw_screen();
      is_win_resized = 0;
    }
    else {
      // non-sigwinch induced error
      std::exit(1);
    }
  }

  if (read(STDIN_FILENO, &c, 1) != 1) {
    perror("read");
    std::exit(1);
  }
  editor.last_inputted_char = c;
  switch (editor.mode) {
    case vium::modes::NORMAL:
      normal_mode(c);
      break;
    case vium::modes::INSERT:
      insert_mode(c);
      break;
    case vium::modes::COMMAND:
      command_mode(c);
      break;
  }
}

void read_in_file(const char *filename) {
  // open file
  int read_fd = open(filename, O_RDONLY);
  if (read_fd < 0) {
    perror("fileno");
    std::exit(1);
  }

  struct stat file_info;
  if (fstat(read_fd, &file_info) == -1) {
    perror("fstat");
    std::cerr << "failed to get file information for passed in file: " << filename << std::endl;
    close(read_fd);
    std::exit(1);
  }

  if (!S_ISREG(file_info.st_mode)) {
    std::cerr << "second argument must be a regular file" << std::endl;
    close(read_fd);
    std::exit(1);
  }

  // if file size is > 1mb don't read it
  if (file_info.st_size > 1'000'000) {
    std::cerr << "file must be < 1MB" << filename << std::endl;
    close(read_fd);
    std::exit(1);
  }

  close(read_fd);

  std::ifstream in(filename, std::ios::binary);
  if (!in) {
    std::exit(1);
  }
  std::string line;
  while(std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    editor.rows.push_back(std::move(line));
  }
  if (editor.rows.empty()) {
    editor.rows.emplace_back();
  }
}

void write_editor_info() {
  std::string mode_text;
  switch (editor.mode) {
    case vium::modes::NORMAL:
      mode_text = "-- NORMAL --";
      break;
    case vium::modes::INSERT:
      mode_text = "-- INSERT --";
      break;
    default:
      mode_text = "-- UNKNOWN --";
  }
  std::string editor_info = std::format("{} | {} | cursor: {},{} | row start,end: {},{} | "
      "col start,end: {},{} | row length: {}",
      mode_text, static_cast<int>(editor.last_inputted_char), editor.cursor_row, editor.cursor_col,
      editor.row_start, editor.row_end, editor.col_start, editor.col_end, editor.rows[editor.cursor_row].size());

  editor.write_to_end_of_line(editor_info, editor.col_start);
}

void draw_screen() {
  vium::clear_screen();
  // scroll the window to the cursor's position so that the correct text is displayed
  editor.scroll_window_to_cursor();

  // move cursor to home position (visually only) to begin rendering
  vium::raw::set_cursor_home();
  for (size_t i = editor.row_start; i <= editor.row_end && i < editor.rows.size(); i++) {
    const std::string& curr_row = editor.rows[i];
    if (editor.col_start <= curr_row.size()) {
      vium::safe_write(curr_row.data() + editor.col_start, std::min(curr_row.size(), editor.col_end + 1) - editor.col_start);
    }
    vium::raw::move_cursor_start_next();
  }

  if (editor.mode == vium::modes::COMMAND) {
    editor.write_to_end_of_line(editor.command, editor.col_start);
    editor.update_cursor_pos_on_screen_cmd();
  }
  else {
    vium::raw::set_cursor_end();
    write_editor_info();
    editor.update_cursor_pos_on_screen();
  }
}

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cout << "Usage: vium [file]" << std::endl;
    return 1;
  }
  read_in_file(argv[1]);
  enable_raw_mode();

  sigset_t sigwinch_set;
  sigemptyset(&sigwinch_set);
  sigaddset(&sigwinch_set, SIGWINCH);
  sigprocmask(SIG_BLOCK, &sigwinch_set, &unblock_winch_sigset);

  struct sigaction win_size_ch_action{};
  win_size_ch_action.sa_handler = sigwinch_handler;
  win_size_ch_action.sa_flags = SA_RESTART;
  if (sigaction(SIGWINCH, &win_size_ch_action, NULL) < 0) {
    perror("sigaction");
    return 1;
  }

  editor.update_window_size();

  while (!editor.should_exit) {
    draw_screen();
    process_input();
  }
  return 0;
}
