module "Frontend" api="src/api.co" {
    uses "Support"
    uses "Diagnostics"
    native "c" {
        include-dir "../Support/include"
        include-dir "../ThirdParty"
        include-dir "../Runtime/include"
    }
}
