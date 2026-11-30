#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "card.hh"

auto run(const Card::Inputs& input) -> Card::Output {
  const auto& arrival = input.arrival;
  const std::unique_ptr<card::Artifact> known(std::visit(
      [](const auto* item) { return item->file()->UnPack(); }, arrival));
  const auto opened = known->open();
  const std::unique_ptr<card::Artifact> direct(input.direct->UnPack());
  const auto* items = input.batch->items();
  if (items->size() != 1 ||
      items->Get(0)->schema()->string_view() != std::string(64, '4') ||
      direct->open() != opened) {
    throw std::runtime_error("Unexpected Collect or Artifact input");
  }
  const auto* element = flatbuffers::GetRoot<inputs::batch::Element>(
      items->Get(0)->bytes()->data());
  if (element->value() != 4)
    throw std::runtime_error("Unexpected Collect item");
  if (!std::filesystem::is_directory(opened) || !Card::params.flag ||
      Card::params.ratio != 1.0 || Card::params.labels.at(0) != "日本語" ||
      card::cancelled() || card::remaining_ms() != 500) {
    throw std::runtime_error("Unexpected contract fixture values");
  }
  const auto* number =
      std::holds_alternative<const inputs::arrival::Number*>(arrival)
          ? std::get<const inputs::arrival::Number*>(arrival)
          : nullptr;
  if (number && number->value() < 0) return {};

  auto [artifact, directory] = card::Artifact::dir();
  const auto file = directory / "value.txt";
  std::ofstream(file) << "test";
  auto upload = card::Artifact::upload(file);

  using card::display::ReceiveStatus;
  const auto view = card::display::view_open(
      "listing", TSUGUMI_VIEW_WINDOW,
      TSUGUMI_VIEW_HIDE_CURSOR | TSUGUMI_VIEW_LOCK_POINTER |
          TSUGUMI_VIEW_UNDECORATED | TSUGUMI_VIEW_PLACE,
      640, 480, 0.5f, 0.25f);
  const auto route = card::display::route_register(view.session);
  const auto message = card::display::recv();
  if (message.status != ReceiveStatus::kMessage ||
      !std::ranges::equal(message.route.bytes, route.bytes) ||
      !std::ranges::equal(message.session.bytes, view.session.bytes) ||
      message.bytes != std::vector<uint8_t>{42} ||
      card::display::recv(0).status != ReceiveStatus::kTimeout ||
      card::display::recv(1).status != ReceiveStatus::kCancelled) {
    throw std::runtime_error("Unexpected receive status");
  }
  card::display::route_unregister(route);
  if (card::display::send(view.session, std::vector<uint8_t>{42}) != 0 ||
      card::display::send_raw(
          view.session, std::vector<uint8_t>(TSUGUMI_MESSAGE_MAX, 42)) != 0 ||
      card::display::send(view.session,
                          std::vector<uint8_t>(TSUGUMI_MESSAGE_MAX + 5)) >= 0) {
    throw std::runtime_error("Unexpected view send status");
  }
  card::display::view_close(view.session);
  card::display::view_close(view.session);
  try {
    static_cast<void>(card::display::route_register(view.session));
    throw std::runtime_error("Registered a route on a closed window");
  } catch (const card::display::WindowClosed&) {
  }
  const auto close = card::display::recv();
  if (close.status != ReceiveStatus::kClose || !close.bytes.empty() ||
      !std::ranges::equal(close.route.bytes, view.route.bytes) ||
      !std::ranges::equal(close.session.bytes, view.session.bytes)) {
    throw std::runtime_error("Unexpected close event");
  }
  std::thread background([] {
    const auto reply = card::display::recv();
    if (reply.status == ReceiveStatus::kMessage)
      card::display::send(card::display::view_open("background").session,
                          reply.bytes);
  });
  background.detach();

  Card::Output output;
  auto& listing = output.listing.emplace();
  listing.value = Card::params.offset + (number ? number->value() : 20);
  listing.nested = std::make_unique<outputs::ChildT>();
  listing.nested->file = std::make_unique<card::Artifact>(std::move(artifact));
  listing.files.push_back(std::make_unique<card::Artifact>(std::move(upload)));
  listing.files.push_back(std::make_unique<card::Artifact>(*known));
  auto [choice, unused] = card::Artifact::dir(false);
  listing.choice.Set(std::move(choice));
  return output;
}
