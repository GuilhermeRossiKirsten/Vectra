#include "terminal/widgets.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "terminal/line_editor.hpp"
#include "terminal/path_completion.hpp"
#include "terminal/screen.hpp"
#include "terminal/style.hpp"
#include "terminal/text.hpp"

namespace vanta::cli {

namespace {

constexpr std::string_view kInputMarker = "› ";
constexpr std::size_t kInputMarkerWidth = 2;
constexpr std::size_t kMaxCandidatesShown = 8;
constexpr std::size_t kProgressBarWidth = 40;
constexpr auto kProgressRedrawInterval = std::chrono::milliseconds(100);

std::size_t widest_label(const std::vector<Choice>& choices) {
  std::size_t width = 0;
  for (const Choice& choice : choices) {
    width = std::max(width, character_count(choice.label));
  }
  return width;
}

// `page_size` é quantas linhas cabem na tela. Em janelas pequenas, a lista rola com a seleção.
Frame choice_frame(const ChoiceRequest& request, std::size_t selected, std::size_t page_size) {
  Frame frame;
  frame.title = request.title;
  frame.body = request.intro;
  frame.hints = "↑/↓ escolher   Enter confirmar   " + request.back_hint;
  if (!frame.body.empty()) {
    frame.body.emplace_back();
  }

  const std::size_t first_choice_line = frame.body.size();
  const std::size_t label_width = widest_label(request.choices);
  for (std::size_t index = 0; index < request.choices.size(); ++index) {
    const Choice& choice = request.choices[index];
    const std::string label = pad_right(choice.label, label_width);
    const std::string marked_label =
        index == selected ? style::accent("❯ ") + style::bold(style::accent(label)) : "  " + label;
    frame.body.push_back(marked_label + "   " + style::dim(choice.description));
  }

  const std::size_t first_line = first_visible_line(first_choice_line + selected, page_size);
  frame.body.erase(frame.body.begin(),
                   frame.body.begin() + static_cast<std::ptrdiff_t>(first_line));
  return frame;
}

Frame text_frame(const TextRequest& request, const LineEditor& editor, const std::string& error,
                 const std::vector<std::string>& candidates, std::size_t input_width) {
  const LineEditor::View view = editor.view(input_width);

  Frame frame;
  frame.title = request.title;
  frame.body.push_back(request.prompt);
  frame.body.emplace_back();
  frame.body.push_back(style::accent(kInputMarker) + view.text);
  frame.cursor = CursorPosition{frame.body.size() - 1, kInputMarkerWidth + view.cursor_column};
  frame.hints = request.complete_paths ? "Tab completar   Enter confirmar   Esc voltar"
                                       : "Enter confirmar   Esc voltar";

  if (!error.empty()) {
    frame.body.emplace_back();
    frame.body.push_back(style::failure(error));
  }
  if (!candidates.empty()) {
    frame.body.emplace_back();
    const std::size_t shown = std::min(candidates.size(), kMaxCandidatesShown);
    for (std::size_t index = 0; index < shown; ++index) {
      frame.body.push_back(style::dim("  " + candidates[index]));
    }
    if (candidates.size() > shown) {
      frame.body.push_back(style::dim(std::format("  e mais {}", candidates.size() - shown)));
    }
  }
  return frame;
}

// Aplica uma tecla de edição. As demais teclas são ignoradas.
void apply_edit_key(LineEditor& editor, const Key& key) {
  switch (key.type) {
    case KeyType::Character:
      editor.insert(key.text);
      break;
    case KeyType::Backspace:
      editor.erase_before_cursor();
      break;
    case KeyType::Delete:
      editor.erase_at_cursor();
      break;
    case KeyType::Left:
      editor.move_left();
      break;
    case KeyType::Right:
      editor.move_right();
      break;
    case KeyType::Home:
      editor.move_home();
      break;
    case KeyType::End:
      editor.move_end();
      break;
    default:
      break;
  }
}

std::string percentage(double fraction) {
  return std::format("{:3.0f}%", std::clamp(fraction, 0.0, 1.0) * 100.0);
}

}  // namespace

std::size_t move_selection(std::size_t current, int delta, std::size_t count) {
  if (count == 0) {
    return 0;
  }
  const auto size = static_cast<long long>(count);
  const long long moved = (static_cast<long long>(current) + delta) % size;
  return static_cast<std::size_t>(moved < 0 ? moved + size : moved);
}

std::size_t clamp_scroll(std::size_t top, std::size_t line_count, std::size_t page_size) {
  const std::size_t last_top = line_count > page_size ? line_count - page_size : 0;
  return std::min(top, last_top);
}

std::size_t first_visible_line(std::size_t line, std::size_t page_size) {
  return line >= page_size ? line - page_size + 1 : 0;
}

std::optional<std::size_t> ask_choice(Terminal& terminal, const ChoiceRequest& request) {
  std::size_t selected = request.initial;
  while (true) {
    draw(terminal, choice_frame(request, selected, body_capacity(terminal)));

    const Key key = terminal.read_key();
    switch (key.type) {
      case KeyType::Up:
        selected = move_selection(selected, -1, request.choices.size());
        break;
      case KeyType::Down:
      case KeyType::Tab:
        selected = move_selection(selected, 1, request.choices.size());
        break;
      case KeyType::Enter:
        return selected;
      case KeyType::Escape:
      case KeyType::Interrupted:
        return std::nullopt;
      default:
        break;
    }
  }
}

std::optional<std::string> ask_text(Terminal& terminal, const TextRequest& request) {
  LineEditor editor(request.initial_text);
  std::string error;
  std::vector<std::string> candidates;

  while (true) {
    const auto columns = static_cast<std::size_t>(terminal.size().columns);
    const std::size_t reserved = kInputMarkerWidth + 2;  // margens esquerda e direita
    const std::size_t input_width = columns > reserved ? columns - reserved : 1;
    draw(terminal, text_frame(request, editor, error, candidates, input_width));

    const Key key = terminal.read_key();
    switch (key.type) {
      case KeyType::Enter:
        error = request.validate ? request.validate(editor.text()) : "";
        if (error.empty()) {
          return editor.text();
        }
        break;
      case KeyType::Escape:
      case KeyType::Interrupted:
        return std::nullopt;
      case KeyType::Tab:
        if (request.complete_paths) {
          PathCompletion completion = complete_path(editor.text());
          editor.set_text(std::move(completion.text));
          candidates = std::move(completion.candidates);
        }
        break;
      case KeyType::Resized:
        break;
      default:
        apply_edit_key(editor, key);
        error.clear();
        candidates.clear();
        break;
    }
  }
}

bool ask_password(Terminal& terminal, const std::string& title, const std::string& prompt,
                  const std::string& error, SecretBuffer& secret) {
  secret.clear();
  std::string current_error = error;

  while (true) {
    Frame frame;
    frame.title = title;
    frame.hints = "Enter confirmar   Esc voltar";
    if (!current_error.empty()) {
      frame.body.push_back(style::failure(current_error));
      frame.body.emplace_back();
    }
    frame.body.push_back(prompt);
    frame.body.push_back(style::dim("Nada aparece na tela enquanto você digita."));
    frame.body.emplace_back();
    frame.body.push_back(style::accent(kInputMarker));
    frame.cursor = CursorPosition{frame.body.size() - 1, kInputMarkerWidth};
    draw(terminal, frame);

    switch (terminal.read_secret(secret)) {
      case SecretInput::Confirmed:
        if (!secret.empty()) {
          return true;
        }
        current_error = "A senha não pode ficar vazia.";
        break;
      case SecretInput::Cancelled:
      case SecretInput::Interrupted:
        secret.clear();
        return false;
      case SecretInput::Resized:
        break;
    }
  }
}

void show_message(Terminal& terminal, const std::string& title,
                  const std::vector<std::string>& lines) {
  Frame frame;
  frame.title = title;
  frame.body = lines;
  frame.hints = "Pressione qualquer tecla para voltar";
  while (true) {
    draw(terminal, frame);
    if (terminal.read_key().type != KeyType::Resized) {
      return;
    }
  }
}

void show_scrollable(Terminal& terminal, const std::string& title,
                     const std::vector<std::string>& header,
                     const std::vector<std::string>& lines) {
  std::size_t top = 0;
  while (true) {
    const std::size_t capacity = body_capacity(terminal);
    const std::size_t page_size = capacity > header.size() ? capacity - header.size() : 1;
    top = clamp_scroll(top, lines.size(), page_size);
    const std::size_t bottom = std::min(top + page_size, lines.size());

    Frame frame;
    frame.title =
        std::format("{} ({} a {} de {})", title, lines.empty() ? 0 : top + 1, bottom, lines.size());
    frame.body = header;
    frame.body.insert(frame.body.end(), lines.begin() + static_cast<std::ptrdiff_t>(top),
                      lines.begin() + static_cast<std::ptrdiff_t>(bottom));
    frame.hints = "↑/↓ rolar   PgUp/PgDn página   Esc voltar";
    draw(terminal, frame);

    switch (terminal.read_key().type) {
      case KeyType::Up:
        top = top > 0 ? top - 1 : 0;
        break;
      case KeyType::Down:
        ++top;
        break;
      case KeyType::PageUp:
        top = top > page_size ? top - page_size : 0;
        break;
      case KeyType::PageDown:
        top += page_size;
        break;
      case KeyType::Home:
        top = 0;
        break;
      case KeyType::End:
        top = lines.size();
        break;
      case KeyType::Escape:
      case KeyType::Enter:
      case KeyType::Interrupted:
        return;
      default:
        break;
    }
  }
}

ProgressScreen::ProgressScreen(Terminal& terminal, std::string title)
    : terminal_(terminal), title_(std::move(title)), started_at_(Clock::now()) {}

double ProgressScreen::elapsed_seconds() const {
  return std::chrono::duration<double>(Clock::now() - started_at_).count();
}

bool ProgressScreen::update(const Progress& progress) {
  if (progress.stage == ProgressStage::DerivingKeys) {
    draw_deriving_keys();
    return !interrupt_requested();
  }

  const Clock::time_point now = Clock::now();
  if (!processing_started_at_.has_value()) {
    processing_started_at_ = now;
  }

  // Redesenhar a cada chunk gastaria tempo à toa. O último aviso sempre aparece.
  const bool finished = progress.done_bytes >= progress.total_bytes;
  const bool redraw_due = !last_draw_.has_value() || now - *last_draw_ >= kProgressRedrawInterval;
  if (finished || redraw_due) {
    draw_processing(progress);
    last_draw_ = now;
  }
  return !interrupt_requested();
}

void ProgressScreen::draw_deriving_keys() {
  Frame frame;
  frame.title = title_;
  frame.body = {
      "Derivando as chaves a partir da senha...", "",
      style::dim("O Argon2id é lento de propósito: isso encarece ataques de força bruta.")};
  frame.hints = "Ctrl+C cancela assim que esta etapa terminar";
  draw(terminal_, frame);
}

void ProgressScreen::draw_processing(const Progress& progress) {
  const double fraction = progress.total_bytes == 0 ? 1.0
                                                    : static_cast<double>(progress.done_bytes) /
                                                          static_cast<double>(progress.total_bytes);
  const double seconds =
      std::chrono::duration<double>(Clock::now() - *processing_started_at_).count();

  std::string speed = "calculando...";
  if (seconds > 0.2 && progress.done_bytes > 0) {
    const double bytes_per_second = static_cast<double>(progress.done_bytes) / seconds;
    const std::uint64_t remaining =
        progress.total_bytes - std::min(progress.done_bytes, progress.total_bytes);
    speed =
        std::format("{}/s, faltam {}", format_bytes(static_cast<std::uint64_t>(bytes_per_second)),
                    format_duration(static_cast<double>(remaining) / bytes_per_second));
  }

  const auto columns = static_cast<std::size_t>(terminal_.size().columns);
  const std::size_t path_width = columns > 12 ? columns - 12 : 1;

  Frame frame;
  frame.title = title_;
  frame.body = {
      style::accent(render_progress_bar(fraction, kProgressBarWidth)) + " " + percentage(fraction),
      "",
      std::format("{} de {}", format_bytes(progress.done_bytes),
                  format_bytes(progress.total_bytes)),
      speed,
      "",
      style::dim("Arquivo: " + shorten_middle(printable(progress.current_path), path_width)),
  };
  frame.hints = "Ctrl+C cancela";
  draw(terminal_, frame);
}

}  // namespace vanta::cli
