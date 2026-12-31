fn main() {
    println!("cargo:rerun-if-changed=assets");
    #[cfg(windows)]
    winresource::WindowsResource::new().set_icon("assets/icon.ico").compile().expect("the icon should embed");
}
