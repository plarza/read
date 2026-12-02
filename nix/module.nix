# The Read node as a systemd unit, keeping everyone's files in /var/lib/read-node.
{
  config,
  lib,
  ...
}:
let
  cfg = config.services.read-node;
in
{
  options.services.read-node = {
    enable = lib.mkEnableOption "the Read node";
    package = lib.mkOption { type = lib.types.package; };
    port = lib.mkOption {
      type = lib.types.port;
      default = 3051;
    };
    environment = lib.mkOption {
      type = lib.types.attrsOf lib.types.str;
      default = { };
      description = "READ_QUOTA, READ_QUOTAS, READ_MAX_TOTAL and the rest.";
    };
    slice = lib.mkOption {
      type = lib.types.str;
      default = "system.slice";
    };
  };

  config = lib.mkIf cfg.enable {
    systemd.services.read-node = {
      description = "Read node";
      after = [ "network-online.target" ];
      wants = [ "network-online.target" ];
      wantedBy = [ "multi-user.target" ];
      environment = {
        READ_DATA = "/var/lib/read-node";
        READ_PORT = toString cfg.port;
      }
      // cfg.environment;
      serviceConfig = {
        ExecStart = lib.getExe cfg.package;
        DynamicUser = true;
        StateDirectory = "read-node";
        StateDirectoryMode = "0700";
        ProtectSystem = "strict";
        ProtectHome = true;
        PrivateTmp = true;
        PrivateDevices = true;
        NoNewPrivileges = true;
        RestrictAddressFamilies = [
          "AF_UNIX"
          "AF_INET"
          "AF_INET6"
        ];
        CapabilityBoundingSet = "";
        SystemCallFilter = [ "@system-service" ];
        UMask = "0077";
        MemoryMax = "256M";
        Slice = cfg.slice;
        Restart = "always";
        RestartSec = "2s";
      };
    };
  };
}
