module "Support" api="src/api.co" {
    native "c" {
        include-dir "include"
    }
}
