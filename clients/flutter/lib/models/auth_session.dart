class AuthSession {
  const AuthSession({
    required this.token,
    required this.userId,
    required this.displayName,
    this.email = '',
    this.isLocalProfile = false,
  });

  final String token;
  final String userId;
  final String displayName;
  final String email;
  final bool isLocalProfile;

  bool get isValid => userId.trim().isNotEmpty;
}
