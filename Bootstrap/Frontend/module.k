module "Frontend" {
    uses "Diagnostics"
    native "c" {
        include-dir "../../ThirdParty"
    }
}
