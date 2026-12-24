//! Desktop mobile-viewport runner for the EvaPulse companion.
//!
//! Opens the same Slint UI used on Android, sized to the Samsung Galaxy A21s
//! logical viewport of 360×800 dp (720×1600 physical pixels at 2.0× density).

mod ui_wiring;

use slint::ComponentHandle;

fn main() -> Result<(), slint::PlatformError> {
    let window = evapulse_ui::MainWindow::new()?;
    window
        .window()
        .set_size(slint::LogicalSize::new(360.0, 800.0));
    ui_wiring::attach(&window);
    ui_wiring::probe_device();
    window.run()
}
