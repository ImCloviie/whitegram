fn main() {
	println!("cargo:rerun-if-changed=res/setup.rc");
	println!("cargo:rerun-if-changed=res/setup.manifest");
	embed_resource::compile("res/setup.rc", embed_resource::NONE)
		.manifest_required()
		.unwrap();
}
